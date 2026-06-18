#pragma once

// TradeCommander — the bigtrader brain (DESIGN-bigtrader.md). A phase machine
// that wins by ARBITRAGING the market maker instead of mining the rocket chain:
//
//   RAMP      mine tier-1 raws (granite + sellables), build a few miners
//             (raise the holding cap + parallelise mining).
//   FIRST_RP  once the market opens, get ONE Rocket Part as cheaply as possible
//             (adaptive: sell mined raws for granite, then buy the 5 inputs).
//   SELL      sell that 1 RP for ~600k granite.
//   BUY_INPUTS  spend the windfall on inputs for many RPs (price irrelevant).
//   DUMP      clear the granite (it zeroes energy regen via holding tax) by
//             resting a huge bid the MM crosses at our maker price next refresh.
//   FINAL     craft Rocket Parts to the win quota in the assembler.
//
// Trades cost NO energy, so SELL/BUY/DUMP run during holding-tax paralysis. The
// market view comes from the /trades ws (Market); our own holdings come from
// /update (World), authoritative for fills.
//
// MINERS are driven by the SAME proven per-bot executor as the default
// Commander (ExecuteIntent in intent/bot_intent.h) — commit-and-wait mining,
// real job-id from the HTTP response, path-block reroute, energy-aware MineWant,
// delivery state machine. We only supply a focused stage-1 goal-picker (nearest
// reachable tier-1 tile → deliver → scout). No hand-rolled action issuing.
//
// v1 scope: single-factory FINAL. The 2nd-factory parallel assembly + relocate
// + scout-alert (DESIGN phases 5-6) are the next increment.

#include "base_client/bot.h"
#include "base_types.h"
#include "intent/bot_intent.h" // Intent, Step, ExecuteIntent, detail::*
#include "json/map_config.h"
#include "json/trade_config.h"
#include "json/variant.h"
#include "market.h"
#include "pathing.h"
#include "world.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <spdlog/fmt/fmt.h>
#include <spdlog/spdlog.h>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace miningbots::client {

class TradeCommander {
public:
  enum class Phase { Ramp, FirstRp, Sell, BuyInputs, Dump, Final };

  TradeCommander(const json::MapConfig &config, const json::TradeConfig &tc,
                 Market *market)
      : config_(config), trade_(tc), market_(market) {
    ResolveIds();
    if (const char *m = std::getenv("BT_INPUT_MULTIPLE"))
      input_multiple_ = std::max(1, atoi(m));
    if (const char *n = std::getenv("BT_TARGET_MINERS"))
      target_miners_ = std::max(0, atoi(n));
    if (const char *c = std::getenv("BT_CAP_BOTS"))
      cap_bots_ = std::max(0, atoi(c));
    if (const char *f = std::getenv("BT_FACTORY_FOLLOW"))
      factory_follow_ = atoi(f) != 0;
    if (const char *p = std::getenv("BT_PARALLEL"))
      parallel_ = atoi(p) != 0;
    // SAFETY: parallel mode buys a DOUBLE input kit (cheap from the windfall) so
    // factory-2 only ever draws from the surplus second kit. The assembler keeps a
    // full 20-rocket kit at all times and can finish solo if factory-2 stalls —
    // the 2nd factory is pure speed-up, never a risk to the win.
    if (parallel_ && input_multiple_ < 2)
      input_multiple_ = 2;
  }

  void Tick(World &world, std::vector<Bot> &bots) {
    if (world.factory_id == 0)
      return; // no factory yet — wait for first bot_updates

    std::unordered_map<BotId, Bot *> actors;
    for (auto &b : bots)
      actors[b.bot_id_] = &b;

    UpdateDumpProgress();
    AdvancePhase(world);
    if (phase_ != last_logged_phase_) {
      SPDLOG_INFO("bigtrader: phase = {} (granite={}, rp={})", PhaseName(phase_),
                  world.FactoryHolding(currency_), world.FactoryHolding(rp_id_));
      last_logged_phase_ = phase_;
    }

    DriveFactory(world, actors);
    // Parallel: drive the 2nd factory (craft from staged surplus + ship RPs home).
    // No-op until it exists (FINAL). Pure upside — never blocks the solo path.
    if (parallel_)
      DriveSecondFactory(world, actors);
    // Mine only up to BUY_INPUTS. Once the kit is bought we forget mining: more
    // mined raw would only pile onto the holding tax, and from DUMP onward the
    // stream stays alive without the miner heartbeat — the dump cross + cap-scout
    // builds bridge DUMP, the craft jobs bridge FINAL, and the 3 s stall watchdog
    // backstops any gap. (Pre-DUMP the factory only issues instant trades, so the
    // miners are still needed there to keep the /update stream flowing.)
    if (phase_ < Phase::Dump)
      DriveMiners(world, actors);
  }

private:
  // ======================================================================
  //  Phase machine
  // ======================================================================

  void AdvancePhase(const World &world) {
    int rp = world.FactoryHolding(rp_id_);
    auto bump = [&](Phase p) { if ((int)p > (int)phase_) phase_ = p; };

    // Every transition fires on an OBSERVED EVENT, never on a granite magnitude.
    // Holdings are int16 server-side (max 32767): the ~545k RP windfall is
    // unrepresentable, so any "granite >= N" gate is meaningless. Watch what
    // actually happened instead.
    if (MarketOpen())
      bump(Phase::FirstRp);

    // FIRST_RP -> SELL: a craftable Rocket Part is in the factory.
    if (rp >= 1)
      bump(Phase::Sell);

    // SELL -> BUY_INPUTS: the sale EXECUTED. We issued the /sell while holding the
    // RP and it has since left the factory (rp back to 0) -> the granite (capped
    // 32767) has landed. Gate on the order completing, not on a windfall size.
    if (sell_issued_ && rp == 0)
      bump(Phase::BuyInputs);

    // BUY_INPUTS -> DUMP: the full win-kit of inputs is held.
    if (phase_ == Phase::BuyInputs &&
        InputsReady(world, win_target_ * input_multiple_))
      bump(Phase::Dump);

    // DUMP -> FINAL: the dump bid FILLED (the MM refresh crossed it), so the
    // granite escrow is released and the holding tax lifts -> energy regen is back
    // for the final crafts. Detected from the order leaving the book (see
    // UpdateDumpProgress), not from cargo granite -- escrow zeroed that the moment
    // we rested the bid.
    if (phase_ == Phase::Dump && dump_done_)
      bump(Phase::Final);
  }

  // Watch our resting dump bid: once we've seen it on the book, its later
  // DISAPPEARANCE means the MM refresh crossed it (granite spent for 1 Vib, escrow
  // released, tax lifted). That -- not cargo granite, which escrow zeroed at rest
  // -- is the true "dump done" signal.
  void UpdateDumpProgress() {
    if (!dump_posted_ || dump_done_ || dump_order_id_ == 0 || market_ == nullptr)
      return;
    if (market_->HasOrder(dump_order_id_))
      dump_seen_resting_ = true;
    else if (dump_seen_resting_)
      dump_done_ = true;
  }

  bool MarketOpen() const {
    // After the MM start delay the snapshot carries a tradeable ask ladder.
    return market_ != nullptr && market_->BestAsk(steel_id_).has_value();
  }

  // ======================================================================
  //  Factory sequence
  // ======================================================================

  void DriveFactory(World &world, std::unordered_map<BotId, Bot *> &actors) {
    BotId fid = world.factory_id;
    auto sit = world.our_bots.find(fid);
    if (sit == world.our_bots.end() || sit->second.job_id != 0 ||
        sit->second.server_busy || OnCooldown(fid, world))
      return; // busy or waiting on an async trade fill
    auto ait = actors.find(fid);
    if (ait == actors.end())
      return;
    Bot &f = *ait->second;

    // Escrow control: any stray resting order (an unfilled remainder we didn't
    // intend) ties up cargo/granite that counts toward the holding tax and can
    // zero our regen. Cancel it first to refund the escrow. The dump bid is the
    // ONLY order we intend to rest, and it is tracked separately.
    if (CancelStrayOrder(world, f))
      return;

    switch (phase_) {
    case Phase::Ramp:
      FactoryRamp(world, f);
      // The RAMP factory has nothing to craft yet (no energy needed), so instead
      // of sitting still while miners haul granite back and forth, walk it toward
      // the mining centroid (and away from rivals). Shorter delivery trips bank
      // granite faster, so the full buy-the-first-RP-inputs kit is ready the
      // instant the market opens (~30 s) — the whole bigtrader edge hinges on
      // trading at open. Only when we didn't just issue a build this tick.
      if (factory_follow_) {
        auto fit = world.our_bots.find(f.bot_id_);
        if (fit != world.our_bots.end() && fit->second.job_id == 0)
          FactoryFollow(world, f);
      }
      break;
    case Phase::FirstRp:   FactoryFirstRp(world, f); break;
    case Phase::Sell:      FactorySell(world, f); break;
    case Phase::BuyInputs: FactoryBuyInputs(world, f); break;
    case Phase::Dump:      FactoryDump(world, f); break;
    case Phase::Final:     FactoryFinal(world, f); break;
    }
  }

  void FactoryRamp(World &world, Bot &f) {
    if (target_miners_ <= 0)
      return;
    if (world.CountVariant(json::Variant::kMiningBot) >= target_miners_)
      return;
    if (world.FactoryHolding(vib_id_) >= MinerVibCost() &&
        FactoryEnergy(world) >= detail::BuildEnergyOf(world, json::Variant::kMiningBot))
      IssueJob(f, world, f.BuildBot(json::Variant::kMiningBot), "build miner");
  }

  // RAMP staging target: the centroid of our mining bots, nudged AWAY from the
  // enemy centroid (so we settle near our own granite, not in a contested/rival
  // cluster). nullopt until we have a miner to follow (then the factory stays put).
  std::optional<json::Position> RampStagingTarget(const World &world) const {
    long sx = 0, sy = 0;
    int n = 0;
    for (const auto &[id, st] : world.our_bots)
      if (st.variant == json::Variant::kMiningBot) {
        sx += st.position.x;
        sy += st.position.y;
        ++n;
      }
    if (n == 0)
      return std::nullopt; // no miners yet → nothing to follow
    double mx = (double)sx / n, my = (double)sy / n;
    long ex = 0, ey = 0;
    int en = 0;
    for (const auto &[id, pos] : world.enemy_bots) {
      ex += pos.x;
      ey += pos.y;
      ++en;
    }
    if (en > 0) {
      double cex = (double)ex / en, cey = (double)ey / en;
      double vx = mx - cex, vy = my - cey;
      double len = std::hypot(vx, vy);
      if (len > 1e-3) { // push a few tiles away from the rival centroid
        mx += kEnemyPush * vx / len;
        my += kEnemyPush * vy / len;
      }
    }
    int tx = std::clamp((int)std::lround(mx), 0, world.max_x() - 1);
    int ty = std::clamp((int)std::lround(my), 0, world.max_y() - 1);
    return json::Position{(Kilometer)tx, (Kilometer)ty};
  }

  // Walk the factory one step toward the RAMP staging target. Reuses the proven
  // IntentRelocating executor (commit-and-move, energy-gated, path-block reroute);
  // job_id gating in DriveFactory stops a re-issue while the move job is live. A
  // settle radius prevents thrash once we're parked on the cluster.
  void FactoryFollow(World &world, Bot &f) {
    auto target = RampStagingTarget(world);
    if (!target)
      return;
    json::Position fpos = world.factory_pos;
    if (detail::WithinDist(fpos, *target, kFollowRadius))
      return; // already parked near the cluster — don't thrash
    Nav nav = BfsTwoPass(fpos, world);
    std::optional<json::Position> stop;
    long best = LONG_MAX;
    for (const auto &[pos, d] : nav.dist) {
      long dx = (long)pos.x - target->x, dy = (long)pos.y - target->y;
      long dd = dx * dx + dy * dy;
      if (dd < best) { best = dd; stop = pos; }
    }
    if (!stop || *stop == fpos)
      return;
    MovementPlan route = BuildMovementPlan(nav, *stop, world);
    if (route.empty())
      return;
    IntentRelocating r;
    r.dest = route.destination();
    r.route = std::move(route);
    auto fit = world.our_bots.find(f.bot_id_);
    if (fit == world.our_bots.end())
      return;
    Intent intent = r;
    ExecuteIntent(intent, fit->second, f, world); // issues the move, sets job_id
  }

  void FactoryFirstRp(World &world, Bot &f) {
    if (HasInputsFor(world, 1)) { // all 5 inputs present → craft the RP
      if (CanCraftRp(world))
        IssueJob(f, world, f.Craft(rp_recipe_), "craft first RP");
      else
        Trace(fmt::format("FIRST_RP wait: have inputs, energy {} < craft cost",
                          FactoryEnergy(world)));
      return;
    }
    const json::CraftRecipe *r = config_.RecipeOf(rp_id_);
    if (!r)
      return;

    // BATCH the whole first-RP kit in ONE tick (sell raws to raise granite, then
    // buy inputs), every order sized off a LOCAL running granite estimate.
    //
    // The old code issued ONE trade per tick off STALE world.FactoryHolding. Two
    // problems compounded: (a) between ticks the /update stream stalls — an idle
    // factory plus energy-dead miners stream nothing, so the next Tick only
    // arrives on the ~12 s reconnect watchdog; (b) the stale holdings over-sized
    // every order, so the server bounced them with "kNotEnoughResources" (83 buy
    // + 81 sell rejects in one run = ~21 s wasted assembling the first RP). One
    // batch off a local estimate fills the kit in ~one round-trip instead.
    long granite = world.FactoryHolding(currency_);

    // Worst-case granite the still-missing inputs cost at our buy limits.
    long need_granite = 0;
    for (const auto &in : r->inputs) {
      int need = in.amount - world.FactoryHolding(in.id);
      if (need > 0)
        need_granite += (long)need * BuyLimit(in.id);
    }

    // (1) RAISE granite: sell spare raws, each sized to min(held, live bid
    // liquidity) so the order FULLY fills now and we never oversell a stale-high
    // cargo (the old per-raw oversell → kNotEnoughResources). Credit the estimate
    // at the (conservative) sell limit — the fill price is the bid, which is ≥
    // that, so the real proceeds are ≥ what we count. Defer vibranium (funds
    // factory/scout builds); only dip into it if the kit is still uncovered.
    auto sell_raw = [&](const auto &c) {
      if (c.id == currency_ || c.amount <= 0 || config_.RecipeOf(c.id))
        return; // skip granite + crafted intermediates
      int lim = SellLimit(c.id);
      int qty = FillableSellQty(c.id, lim, c.amount); // ≤ held, ≤ bid liquidity
      if (qty <= 0)
        return;
      IssueTrade(f, world, f.Sell(c.id, qty, lim), "sell raw for granite");
      granite += (long)qty * lim; // conservative: real proceeds ≥ this
    };
    for (const auto &c : world.factory_cargo) {
      if (granite >= need_granite)
        break;
      if (c.id == vib_id_)
        continue; // defer vibranium
      sell_raw(c);
    }
    if (granite < need_granite) // still short → dip into vibranium last
      for (const auto &c : world.factory_cargo)
        if (c.id == vib_id_)
          sell_raw(c);

    // (2) SPEND granite: buy every still-missing input, sized to min(need,
    // fillable ask liquidity, affordable from the running estimate). Debit each
    // buy so a later buy never over-commits granite an earlier buy already spent.
    // Our local granite ≤ the server's (we credit sells at the bid-undercutting
    // sell limit and debit buys at the ask-crossing buy limit), so a buy sized to
    // granite/lim is always affordable on the server — no kNotEnoughResources.
    bool issued_buy = false;
    for (const auto &in : r->inputs) {
      int need = in.amount - world.FactoryHolding(in.id);
      if (need <= 0)
        continue;
      int lim = BuyLimit(in.id);
      if (lim <= 0)
        continue;
      long qty =
          std::min<long>({need, FillableBuyQty(in.id, lim, need), granite / lim});
      if (qty <= 0)
        continue;
      IssueTrade(f, world, f.Buy(in.id, (int)qty, lim), "buy first-RP input");
      granite -= qty * lim;
      issued_buy = true;
    }

    if (!issued_buy)
      // Nothing buyable this tick (kit unaffordable AND no raw to sell yet) →
      // genuinely waiting on miners. A healthy /trades book here with askqty<=0
      // means the strategy thread reads an empty book (wiring), not us.
      Trace(fmt::format("FIRST_RP wait: granite={}, need={}, no buyable input "
                        "(steel ask={}, askqty={})",
                        granite, need_granite, AskPrice(steel_id_).value_or(-1),
                        market_ ? market_->AskQtyUpTo(steel_id_, BuyLimit(steel_id_))
                                : -1));
  }

  void FactorySell(World &world, Bot &f) {
    // Sell only into a live RP bid — fills at the bid (~600k), never rests our
    // one Rocket Part at a guessed floor.
    if (world.FactoryHolding(rp_id_) >= 1) {
      int lim = SellLimit(rp_id_);
      int qty = FillableSellQty(rp_id_, lim, 1);
      if (qty > 0) {
        IssueTrade(f, world, f.Sell(rp_id_, qty, lim), "sell rocket part");
        sell_issued_ = true; // arms the SELL -> BUY_INPUTS event gate
      }
    }
  }

  void FactoryBuyInputs(World &world, Bot &f) {
    // BATCH every needed input in ONE tick. Trades are synchronous HTTP calls
    // with no job gate (unlike craft/build), so we can fire them all now instead
    // of one per /update. This matters because the /update stream only flows while
    // a bot has an active job; in this phase the factory has none and the (energy-
    // dead) miners issue nothing, so the server streams nothing and the next Tick
    // arrives only when the stall watchdog forces a reconnect (~12 s). One buy per
    // tick at that cadence can't assemble the kit before the game ends — so we buy
    // the whole affordable, fillable kit in this single tick.
    const json::CraftRecipe *r = config_.RecipeOf(rp_id_);
    if (!r)
      return;
    int target = win_target_ * input_multiple_;
    int granite = world.FactoryHolding(currency_); // running local estimate:
    // world holdings won't refresh until the next /update, so we must debit each
    // buy from this local figure to avoid over-committing the int16-capped granite.
    bool issued = false;
    for (const auto &in : r->inputs) {
      // Buy the RP kit PLUS the scouts' resource cost (CapBotExtra) so the FINAL
      // cap-bot builds draw from surplus, never the kit.
      int need =
          in.amount * target + CapBotExtra(in.id) - world.FactoryHolding(in.id);
      if (need <= 0)
        continue;
      int lim = BuyLimit(in.id);
      if (lim <= 0)
        continue;
      // Cap by live book liquidity (no resting remainder = no escrow) AND by the
      // granite we have left in this batch (no unaffordable remainder either).
      int qty = std::min({need, FillableBuyQty(in.id, lim, need), granite / lim});
      if (qty <= 0)
        continue;
      IssueTrade(f, world, f.Buy(in.id, qty, lim), "buy bulk input");
      granite -= qty * lim; // worst-case debit (real fill ≤ this)
      issued = true;
    }
    // Parallel: also buy the 2nd factory's build cost (Vib + Adam) from the
    // windfall — funded by the market, never 3-4 mining sweeps. Bought as surplus
    // here so the FINAL build never robs a rocket input.
    if (parallel_)
      for (const auto &c : config_.BuildCost(json::Variant::kFactoryBot)) {
        int need = c.amount - world.FactoryHolding(c.id);
        if (need <= 0)
          continue;
        int lim = BuyLimit(c.id);
        if (lim <= 0)
          continue;
        int qty = std::min({need, FillableBuyQty(c.id, lim, need), granite / lim});
        if (qty <= 0)
          continue;
        IssueTrade(f, world, f.Buy(c.id, qty, lim), "buy 2nd-factory cost");
        granite -= qty * lim;
        issued = true;
      }
    if (!issued)
      Trace(fmt::format("BUY_INPUTS wait: granite={}, no affordable/fillable input "
                        "(steel askqty={})",
                        world.FactoryHolding(currency_),
                        market_ ? market_->AskQtyUpTo(steel_id_, BuyLimit(steel_id_))
                                : -1));
  }

  void FactoryDump(World &world, Bot &f) {
    int granite = world.FactoryHolding(currency_);
    if (granite <= kDumpBuffer) {
      dump_done_ = true; // nothing meaningful to dump — regen already fine
      return;
    }
    if (dump_posted_)
      return; // bid is resting — wait for the next MM refresh to cross it
    // Step 1: clear every vib ask below our coming bid, so the bid RESTS (a bid
    // posted while cheap asks exist would just fill as taker at ~9 — no dump).
    if (!dump_cleared_) {
      int asks = market_ ? market_->AskQtyUpTo(vib_id_, trade_.market_price_max) : 0;
      if (asks > 0) {
        IssueTrade(f, world, f.Buy(vib_id_, asks, trade_.market_price_max),
                   "clear vib asks");
        return; // re-evaluate next tick (clearing may take a couple of fills)
      }
      dump_cleared_ = true;
    }
    // Step 2: rest the big bid — 1 Vib for ~all remaining granite. Escrows the
    // granite (still taxed) until the next refresh's fresh ask crosses it at our
    // (maker) price, converting the granite into 1 Vib and freeing regen.
    int price = std::min(granite - kDumpBuffer, (int)trade_.market_price_max);
    if (price <= 0)
      return;
    std::string resp = f.Buy(vib_id_, 1, price);
    dump_order_id_ = detail::ParseJobId(resp);
    dump_posted_ = true;
    if (dump_order_id_ == 0)
      dump_done_ = true; // filled immediately (no rest) — granite already gone
    StampCooldown(f.bot_id_, world);
    SPDLOG_INFO("bigtrader: dump bid 1 Vib @ {} -> order {}", price, dump_order_id_);
  }

  void FactoryFinal(World &world, Bot &f) {
    if (world.FactoryHolding(rp_id_) >= win_target_)
      return; // win imminent — server will send kEndInWin
    // Raise the holding cap first (cheap scouts), THEN craft. Each non-factory bot
    // lifts the market holding cap (base + per_bot·#bots), so a heavier input/
    // leftover hold taxes our craft-energy regen less. Built here in FINAL, not
    // during BUY/DUMP, because that is the only window the factory has energy: the
    // 32767 granite hold before the dump cross floors regen at 0. Funded by the
    // extra Steel pre-bought in BUY_INPUTS, and CanBuildCapBot reserves the full
    // remaining RP kit so a scout never robs a craft.
    // Parallel: build ONE 2nd factory from genuine surplus (it keeps a full solo
    // kit + the bought build cost), so it never starves the assembler's own crafts.
    if (parallel_ && BuildSecondFactoryIfReady(world, f))
      return;
    if (cap_bots_built_ < cap_bots_ && CanBuildCapBot(world)) {
      IssueJob(f, world, f.BuildBot(json::Variant::kScoutBot), "build cap scout");
      ++cap_bots_built_;
      return;
    }
    if (HasInputsFor(world, 1) && CanCraftRp(world)) {
      IssueJob(f, world, f.Craft(rp_recipe_), "craft rocket part");
      return;
    }
    // Not crafting this tick (banking energy, or kit momentarily short) → spend the
    // idle slot pushing surplus inputs to factory-2 (a transfer is cheap energy).
    if (parallel_)
      PushInputsToSecondFactory(world, f);
  }

  // The non-assembler factory's id (0 if we have none yet).
  BotId SecondFactoryId(const World &world) const {
    for (BotId id : world.factory_ids)
      if (id != world.assembler_id)
        return id;
    return 0;
  }
  static int HeldInCargo(const BotState &st, ResourceId id) {
    for (const auto &c : st.cargo)
      if (c.id == id)
        return c.amount;
    return 0;
  }
  bool HasKit(const BotState &s2) const {
    const json::CraftRecipe *r = config_.RecipeOf(rp_id_);
    if (!r)
      return false;
    for (const auto &in : r->inputs)
      if (HeldInCargo(s2, in.id) < in.amount)
        return false;
    return true;
  }

  // Build the 2nd factory only from genuine surplus: the assembler must already
  // hold a FULL remaining-RP kit (so it can still finish 20 solo) PLUS the bought
  // factory cost, and have the build energy. Returns true if a build was issued.
  bool BuildSecondFactoryIfReady(World &world, Bot &f) {
    if ((int)world.factory_ids.size() >= 2)
      return false; // already built
    if (FactoryEnergy(world) <
        detail::BuildEnergyOf(world, json::Variant::kFactoryBot))
      return false;
    int crafts_left = win_target_ - world.FactoryHolding(rp_id_);
    if (const json::CraftRecipe *r = config_.RecipeOf(rp_id_))
      for (const auto &in : r->inputs)
        if (world.FactoryHolding(in.id) < in.amount * std::max(0, crafts_left))
          return false; // not even a full solo kit — don't divert to a build
    for (const auto &c : config_.BuildCost(json::Variant::kFactoryBot))
      if (world.FactoryHolding(c.id) < c.amount)
        return false; // can't afford the factory cost
    IssueJob(f, world, f.BuildBot(json::Variant::kFactoryBot), "build 2nd factory");
    return true;
  }

  // Push one input chunk the assembler holds in SURPLUS (beyond its own full
  // remaining kit) to factory-2, keeping ~kF2BatchRockets kits staged there.
  // Returns true if a transfer was issued. Adjacency-gated; if factory-2 spawned
  // out of transfer range this no-ops and the assembler simply finishes solo.
  bool PushInputsToSecondFactory(World &world, Bot &f) {
    BotId f2 = SecondFactoryId(world);
    if (f2 == 0)
      return false;
    auto it2 = world.our_bots.find(f2);
    if (it2 == world.our_bots.end())
      return false;
    const BotState &s2 = it2->second;
    if (!detail::WithinDist(world.factory_pos, s2.position,
                            world.config().action_transfer_max_distance))
      return false; // not adjacent → solo fallback
    if (FactoryEnergy(world) < world.config().action_transfer_energy_per_interval)
      return false;
    const json::CraftRecipe *r = config_.RecipeOf(rp_id_);
    if (!r)
      return false;
    int crafts_left = win_target_ - world.FactoryHolding(rp_id_);
    int xfer = world.config().action_transfer_amount_per_interval;
    for (const auto &in : r->inputs) {
      int reserve = in.amount * std::max(0, crafts_left); // assembler's own need
      int surplus = world.FactoryHolding(in.id) - reserve;
      if (surplus <= 0)
        continue;
      int want = in.amount * kF2BatchRockets;
      int have2 = HeldInCargo(s2, in.id);
      if (have2 >= want)
        continue;
      int amt = std::min({surplus, want - have2, xfer});
      if (amt <= 0)
        continue;
      IssueJob(f, world,
               f.Transfer(f2, s2.position.x, s2.position.y, in.id, amt),
               "push input to factory-2");
      return true;
    }
    return false;
  }

  // Drive the 2nd factory: ship finished RPs home to the assembler, else craft an
  // RP from its staged kit. Pure upside — it only ever holds surplus inputs, so a
  // stall here never blocks the assembler's solo path to 20.
  void DriveSecondFactory(World &world,
                          std::unordered_map<BotId, Bot *> &actors) {
    BotId f2 = SecondFactoryId(world);
    if (f2 == 0)
      return;
    auto sit = world.our_bots.find(f2);
    if (sit == world.our_bots.end() || sit->second.job_id != 0 ||
        sit->second.server_busy || OnCooldown(f2, world))
      return;
    auto ait = actors.find(f2);
    if (ait == actors.end())
      return;
    Bot &g = *ait->second;
    const BotState &s2 = sit->second;
    int xfer = world.config().action_transfer_amount_per_interval;
    // 1. Ship finished Rocket Parts back to the assembler (cargo doesn't pool — the
    //    win counts only the assembler's hold).
    int rp = HeldInCargo(s2, rp_id_);
    if (rp > 0) {
      auto ita = world.our_bots.find(world.assembler_id);
      if (ita != world.our_bots.end() &&
          detail::WithinDist(s2.position, ita->second.position,
                             world.config().action_transfer_max_distance)) {
        int amt = std::min(rp, xfer);
        IssueJob(g, world,
                 g.Transfer(world.assembler_id, ita->second.position.x,
                            ita->second.position.y, rp_id_, amt),
                 "factory-2 ship RP");
        return;
      }
    }
    // 2. Craft an RP from the staged kit.
    if (rp_recipe_ >= 0 && HasKit(s2) &&
        s2.energy >= config_.craft_recipes[rp_recipe_].craft_energy) {
      IssueJob(g, world, g.Craft(rp_recipe_), "factory-2 craft RP");
      return;
    }
    // else: wait for the assembler to push more inputs.
  }

  // A cap scout is buildable only when the factory can spare the build energy AND
  // still keep every input the remaining crafts need — the scout's resource cost
  // must come from genuine surplus (the extra we bought), never the RP kit.
  bool CanBuildCapBot(const World &world) const {
    if (FactoryEnergy(world) <
        detail::BuildEnergyOf(world, json::Variant::kScoutBot))
      return false;
    int crafts_left = win_target_ - world.FactoryHolding(rp_id_);
    for (const auto &c : config_.BuildCost(json::Variant::kScoutBot)) {
      int reserve = RecipeNeed(c.id) * std::max(0, crafts_left);
      if (world.FactoryHolding(c.id) < c.amount + reserve)
        return false;
    }
    return true;
  }
  // Per-unit amount of `id` in the RP recipe (0 if not an input).
  int RecipeNeed(ResourceId id) const {
    if (const json::CraftRecipe *r = config_.RecipeOf(rp_id_))
      for (const auto &in : r->inputs)
        if (in.id == id)
          return in.amount;
    return 0;
  }
  // Extra units of `id` to pre-buy so we can build `cap_bots_` scouts on top of
  // the RP kit (0 if the scout doesn't use `id`).
  int CapBotExtra(ResourceId id) const {
    for (const auto &c : config_.BuildCost(json::Variant::kScoutBot))
      if (c.id == id)
        return c.amount * cap_bots_;
    return 0;
  }

  // ======================================================================
  //  Miners — proven Intent executor + a focused stage-1 goal-picker
  // ======================================================================

  void DriveMiners(World &world, std::unordered_map<BotId, Bot *> &actors) {
    for (auto &[id, state] : world.our_bots) {
      if (state.variant != json::Variant::kMiningBot)
        continue;
      if (state.job_id != 0 || state.server_busy)
        continue; // busy (server truth) — never re-issue over a live job
      auto ait = actors.find(id);
      if (ait == actors.end())
        continue;
      Bot &actor = *ait->second;

      Intent &intent = intents_[id];
      Step step = ExecuteIntent(intent, state, actor, world);
      if (step == Step::Done)
        intent = IntentIdle{};
      if (std::holds_alternative<IntentIdle>(intent)) {
        Nav nav = BfsTwoPass(state.position, world);
        intent = PickMinerGoal(id, state, world, nav, TakenTiles(id));
        // Fire the first action of the new goal this tick (mirrors Commander).
        ExecuteIntent(intent, state, actor, world);
      }
    }
  }

  // Mining tiles currently claimed by OTHER miners (so two never target one).
  std::unordered_set<json::Position> TakenTiles(BotId except) const {
    std::unordered_set<json::Position> taken;
    for (const auto &[bid, intent] : intents_) {
      if (bid == except)
        continue;
      if (auto t = MineTileOf(intent))
        taken.insert(*t);
    }
    return taken;
  }

  static std::optional<json::Position> MineTileOf(const Intent &intent) {
    if (auto *m = std::get_if<IntentMovingToMine>(&intent))
      return m->tile;
    if (auto *m = std::get_if<IntentMining>(&intent))
      return m->tile;
    return std::nullopt;
  }

  Intent PickMinerGoal(BotId /*id*/, const BotState &state, World &world,
                       const Nav &nav,
                       const std::unordered_set<json::Position> &taken) {
    int carried = CargoTotal(state);
    int cap = world.CargoCapacity(state.variant);
    if (carried >= cap)
      if (auto d = MakeDeliver(state, world, nav))
        return *d;
    if (Intent m = TryMine(state, world, nav, taken);
        !std::holds_alternative<IntentIdle>(m))
      return m;
    if (carried > 0)
      if (auto d = MakeDeliver(state, world, nav))
        return *d;
    return MakeScout(state, world, nav);
  }

  struct MineTarget {
    json::Position tile{0, 0};
    json::Position approach{0, 0};
    ResourceId resource_id{0};
  };

  // Nearest reachable tier-1 resource tile (granite + sellables) with an
  // orthogonally-adjacent approach the bot can reach. Faithful to the proven
  // FindMineTarget (orthogonal approach, nav-reached, nearest-first).
  std::optional<MineTarget>
  FindMineTarget(const World &world, const Nav &nav,
                 const std::unordered_set<json::Position> &taken) const {
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    std::optional<MineTarget> best;
    double best_key = std::numeric_limits<double>::max();
    for (const auto &[pos, chunks] : world.resource_tiles) {
      if (taken.count(pos))
        continue;
      ResourceId rid = kNoRes;
      for (const auto &c : chunks)
        if (c.amount > 0 && world.tracked_resources.count(c.id) &&
            world.ResourceTier(c.id) == 1) {
          rid = c.id;
          break;
        }
      if (rid == kNoRes)
        continue; // tier-2 (Silicon) skipped — we never mine it
      for (int k = 0; k < 4; ++k) {
        json::Position a{(Kilometer)(pos.x + dx[k]), (Kilometer)(pos.y + dy[k])};
        if (!world.InBounds(a.x, a.y) || !nav.reached(a))
          continue;
        // Prefer granite (the currency we need to buy intermediates), then
        // nearest. Scale 1e6 ⪢ any path distance.
        double key = (rid == currency_ ? 0.0 : 1e6) + nav.steps_to(a);
        if (key < best_key) {
          best_key = key;
          best = MineTarget{pos, a, rid};
        }
      }
    }
    return best;
  }

  Intent TryMine(const BotState &state, World &world, const Nav &nav,
                 const std::unordered_set<json::Position> &taken) {
    auto t = FindMineTarget(world, nav, taken);
    if (!t)
      return IntentIdle{};
    int mine_dist = world.config().action_mine_max_distance;
    if (detail::WithinDist(state.position, t->tile, mine_dist)) {
      IntentMining m;
      m.tile = t->tile;
      m.resource_id = t->resource_id;
      m.need_cap = world.CargoCapacity(state.variant); // fill cargo (stockpile)
      return m;
    }
    MovementPlan route = BuildMovementPlan(nav, t->approach, world);
    if (route.empty())
      return IntentIdle{};
    IntentMovingToMine m;
    m.tile = t->tile;
    m.approach = t->approach;
    m.resource_id = t->resource_id;
    m.route = std::move(route);
    return m;
  }

  // Deliver the whole load to the assembler. Faithful to MakeDeliveringTo.
  std::optional<IntentDelivering> MakeDeliver(const BotState &state,
                                              const World &world,
                                              const Nav &nav) const {
    BotId dest = world.factory_id;
    if (dest == 0)
      return std::nullopt;
    json::Position dpos = world.factory_pos;
    IntentDelivering d;
    d.factory_id = dest;
    d.factory_pos = dpos;
    int xfer = world.config().action_transfer_max_distance;
    if (detail::WithinDist(state.position, dpos, xfer)) {
      d.sub = IntentDelivering::Sub::NeedToPick;
      return d;
    }
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    std::optional<json::Position> approach;
    int best_d = INT_MAX;
    for (int k = 0; k < 4; ++k) {
      json::Position p{(Kilometer)(dpos.x + dx[k]), (Kilometer)(dpos.y + dy[k])};
      if (!world.InBounds(p.x, p.y) || !nav.reached(p))
        continue;
      int dd = nav.steps_to(p);
      if (dd < best_d) { best_d = dd; approach = p; }
    }
    if (!approach)
      return std::nullopt;
    d.route = BuildMovementPlan(nav, *approach, world);
    if (d.route.empty())
      return std::nullopt;
    d.sub = IntentDelivering::Sub::Moving;
    return d;
  }

  // Scan to reveal the map: grid of scan centers, pick the most-unknown nearest
  // reachable one (simplified BestScanCenter — no rocket-chain frontier bias).
  Intent MakeScout(const BotState &state, const World &world,
                   const Nav &nav) const {
    int r = world.ScanRadiusOf(state.variant);
    std::vector<int> xs = AxisCenters(world.max_x(), r);
    std::vector<int> ys = AxisCenters(world.max_y(), r);
    std::optional<json::Position> best;
    double best_score = -std::numeric_limits<double>::infinity();
    for (int cx : xs)
      for (int cy : ys) {
        json::Position c{(Kilometer)cx, (Kilometer)cy};
        if (world.ScanUnreachable(c))
          continue;
        int unknown = UnknownCount(c, world, r);
        if (unknown == 0)
          continue;
        double dist = std::hypot((double)cx - state.position.x,
                                 (double)cy - state.position.y);
        double score = unknown - 0.5 * dist;
        if (score > best_score) { best_score = score; best = c; }
      }
    if (!best)
      return IntentIdle{};
    IntentScouting s;
    s.center = *best;
    if (world.InScanRange(state.position, *best, state.variant)) {
      s.sub = IntentScouting::Sub::Scanning;
      return s;
    }
    std::optional<json::Position> stop;
    int best_dist = INT_MAX;
    for (const auto &[pos, dist] : nav.dist) {
      if (!world.InScanRange(pos, *best, state.variant))
        continue;
      if (dist < best_dist) { best_dist = dist; stop = pos; }
    }
    if (!stop)
      return IntentIdle{};
    s.route = BuildMovementPlan(nav, *stop, world);
    if (s.route.empty())
      return IntentIdle{};
    s.sub = IntentScouting::Sub::Moving;
    return s;
  }

  // ======================================================================
  //  Production helpers (recipe DAG read from config)
  // ======================================================================

  std::optional<json::ResourceChunk> NextInputToBuy(const World &world, int n) const {
    const json::CraftRecipe *r = config_.RecipeOf(rp_id_);
    if (!r)
      return std::nullopt;
    for (const auto &in : r->inputs) {
      int need = in.amount * n;
      int have = world.FactoryHolding(in.id);
      if (have < need)
        return json::ResourceChunk{in.id, (Kilogram)(need - have)};
    }
    return std::nullopt;
  }
  bool HasInputsFor(const World &world, int n) const {
    return !NextInputToBuy(world, n).has_value();
  }
  bool InputsReady(const World &world, int n) const { return HasInputsFor(world, n); }

  struct InputBuy {
    ResourceId id{0};
    int qty{0};
  };

  // A spare mined raw (not granite, not a craftable) the factory holds — sized
  // to live bid liquidity so the sell FULLY fills (no resting order escrow-
  // locking the raw). Highest-value first (defers vibranium, used for builds).
  std::optional<InputBuy> RawToSell(const World &world) const {
    std::optional<InputBuy> best;
    int best_val = 0;
    for (const auto &c : world.factory_cargo) {
      if (c.id == currency_ || c.amount <= 0 || config_.RecipeOf(c.id))
        continue;
      int qty = FillableSellQty(c.id, SellLimit(c.id), c.amount);
      if (qty <= 0)
        continue; // no bid liquidity for this raw right now
      int val = SeedOrFair(c.id);
      if (val > best_val) { best_val = val; best = InputBuy{c.id, qty}; }
    }
    return best;
  }

  // Units a buy/sell at `limit` would fill against the CURRENT book (capped at
  // `desired`). Sizing to this guarantees the order fully fills — nothing rests,
  // so no escrow counts toward the holding tax.
  int FillableBuyQty(ResourceId id, int limit, int desired) const {
    return std::min(desired, market_ ? market_->AskQtyUpTo(id, limit) : 0);
  }
  int FillableSellQty(ResourceId id, int limit, int desired) const {
    return std::min(desired, market_ ? market_->BidQtyDownTo(id, limit) : 0);
  }

  Energy_t FactoryEnergy(const World &world) const {
    auto it = world.our_bots.find(world.factory_id);
    return it == world.our_bots.end() ? 0 : it->second.energy;
  }
  bool CanCraftRp(const World &world) const {
    if (rp_recipe_ < 0 || rp_recipe_ >= (int)config_.craft_recipes.size())
      return false;
    return FactoryEnergy(world) >= config_.craft_recipes[rp_recipe_].craft_energy;
  }

  // ======================================================================
  //  Pricing
  // ======================================================================

  int SeedOrFair(ResourceId id) const {
    int fair = market_ ? market_->FairPrice(id) : 0;
    return fair > 0 ? fair : trade_.SeedPrice(id);
  }
  std::optional<int> AskPrice(ResourceId id) const {
    if (auto a = market_ ? market_->BestAsk(id) : std::nullopt; a)
      return a->price;
    return std::nullopt;
  }
  std::optional<int> BidPrice(ResourceId id) const {
    if (auto b = market_ ? market_->BestBid(id) : std::nullopt; b)
      return b->price;
    return std::nullopt;
  }
  // Buy limit anchored to the LIVE ask (cross it with a margin so a small drift
  // or another player's order doesn't make us miss the fill). No ask resting →
  // fall back to a fair-based ceiling (the order rests until the MM posts).
  int BuyLimit(ResourceId id) const {
    int base = AskPrice(id) ? *AskPrice(id) + std::max(2, *AskPrice(id) / 5)
                            : SeedOrFair(id) * 2 + trade_.market_spread;
    return std::clamp(base, 1, (int)trade_.market_price_max);
  }
  // Sell limit anchored to the LIVE bid (undercut so we fill against it — the
  // fill price is the bid, not our limit). No bid → a fraction of fair.
  int SellLimit(ResourceId id) const {
    int base = BidPrice(id) ? *BidPrice(id) - std::max(1, *BidPrice(id) / 5)
                            : SeedOrFair(id) / 2;
    return std::max(1, base);
  }

  // ======================================================================
  //  Geometry / cargo helpers (ports of the proven ones)
  // ======================================================================

  static int CargoTotal(const BotState &st) {
    int n = 0;
    for (const auto &c : st.cargo)
      n += c.amount;
    return n;
  }
  int UnknownCount(json::Position center, const World &world, int r) const {
    int n = 0;
    for (int x = center.x - r; x <= center.x + r; ++x)
      for (int y = center.y - r; y <= center.y + r; ++y) {
        if (!world.InBounds(x, y))
          continue;
        if (!world.IsKnown(json::Position{(Kilometer)x, (Kilometer)y}))
          ++n;
      }
    return n;
  }
  std::vector<int> AxisCenters(int extent, int radius) const {
    std::vector<int> centers;
    int stride = 2 * radius + 1;
    for (int c = radius; c < extent; c += stride)
      centers.push_back(c);
    int last = extent - 1 - radius;
    if (last >= 0 && (centers.empty() || centers.back() != last))
      centers.push_back(std::max(0, last));
    if (centers.empty())
      centers.push_back(std::max(0, std::min(extent - 1, radius)));
    return centers;
  }

  // ======================================================================
  //  Action plumbing
  // ======================================================================

  // Real bot jobs (build / craft): record the server job id so the idle gate
  // works the same tick (matches the proven executor).
  void IssueJob(Bot &bot, World &world, std::string &&resp, const char *what) {
    if (detail::IsErrorResponse(resp)) {
      SPDLOG_WARN("bigtrader: {} rejected: {}", what, resp);
      if (resp.find("kBotAlreadyHasJob") != std::string::npos)
        if (auto it = world.our_bots.find(bot.bot_id_); it != world.our_bots.end())
          it->second.server_busy = true;
      return;
    }
    JobId jid = detail::ParseJobId(resp);
    if (auto it = world.our_bots.find(bot.bot_id_); it != world.our_bots.end())
      it->second.job_id = jid;
    SPDLOG_INFO("bigtrader: {} (job {})", what, jid);
  }

  // Trades fill asynchronously (market events, not bot jobs), so we don't gate
  // on a job id — a short cooldown spaces re-issues until the fill lands in
  // /update cargo and the phase logic moves on. /buy and /sell return the resting
  // order id (0 = fully filled); a non-zero id means an unfilled remainder
  // rested and is now escrow we must clear, so we track it for cancellation.
  void IssueTrade(Bot &bot, World &world, std::string &&resp, const char *what) {
    if (detail::IsErrorResponse(resp)) {
      SPDLOG_WARN("bigtrader: {} rejected: {}", what, resp);
    } else {
      JobId oid = detail::ParseJobId(resp);
      if (oid != 0) {
        resting_orders_.insert(oid);
        SPDLOG_WARN("bigtrader: {} left resting order {} (escrow) — will cancel",
                    what, oid);
      } else {
        SPDLOG_INFO("bigtrader: {} filled", what);
      }
    }
    StampCooldown(bot.bot_id_, world);
  }

  // Cancel one stray resting order per idle slot (refunds its escrow → relieves
  // the holding tax). Returns true if it issued a cancel this slot. The dump bid
  // is tracked separately (dump_order_id_) and is never cancelled here.
  bool CancelStrayOrder(World &world, Bot &f) {
    if (resting_orders_.empty())
      return false;
    Id oid = *resting_orders_.begin();
    resting_orders_.erase(oid); // stop tracking regardless (cancel is idempotent)
    std::string resp = f.CancelOrder(oid);
    if (detail::IsErrorResponse(resp))
      SPDLOG_INFO("bigtrader: cancel order {} -> {}", oid, resp);
    else
      SPDLOG_INFO("bigtrader: cancelled stray order {} (escrow refunded)", oid);
    StampCooldown(f.bot_id_, world);
    return true;
  }

  // Rate-limited decision trace: log only when the reason string changes, so an
  // idle factory doesn't spam the log every tick but a stuck state still shows
  // exactly why (chosen input, ask, fillable qty) for one conclusive run.
  void Trace(const std::string &reason) {
    if (reason == last_trace_)
      return;
    last_trace_ = reason;
    SPDLOG_INFO("bigtrader: {}", reason);
  }

  void StampCooldown(BotId id, const World &world) {
    cooldown_until_[id] = world.update_seq() + kTradeCooldown;
  }
  bool OnCooldown(BotId id, const World &world) const {
    auto it = cooldown_until_.find(id);
    return it != cooldown_until_.end() && world.update_seq() < it->second;
  }

  // ======================================================================
  //  Config resolution
  // ======================================================================

  void ResolveIds() {
    for (const auto &w : config_.win_condition)
      if (config_.RecipeOf(w.id)) {
        rp_id_ = w.id;
        win_target_ = w.amount;
      }
    for (int i = 0; i < (int)config_.craft_recipes.size(); ++i)
      if (config_.craft_recipes[i].output_id == rp_id_)
        rp_recipe_ = i;
    if (const json::CraftRecipe *r = config_.RecipeOf(rp_id_)) {
      int max_amt = 0;
      for (const auto &in : r->inputs)
        if (in.amount > max_amt) { max_amt = in.amount; steel_id_ = in.id; }
    }
    for (const auto &c : config_.BuildCost(json::Variant::kMiningBot))
      vib_id_ = c.id;
  }
  int MinerVibCost() const {
    for (const auto &c : config_.BuildCost(json::Variant::kMiningBot))
      if (c.id == vib_id_)
        return c.amount;
    return 50;
  }

  static const char *PhaseName(Phase p) {
    switch (p) {
    case Phase::Ramp: return "RAMP";
    case Phase::FirstRp: return "FIRST_RP";
    case Phase::Sell: return "SELL";
    case Phase::BuyInputs: return "BUY_INPUTS";
    case Phase::Dump: return "DUMP";
    case Phase::Final: return "FINAL";
    }
    return "?";
  }

  // ======================================================================
  //  Constants / knobs / state
  // ======================================================================

  static constexpr ResourceId kNoRes = 0xFFFF;
  static constexpr int kTierBuyCap = 150;            // MM units/refresh
  static constexpr int kDumpBuffer = 50;             // granite left after dump
  static constexpr uint64_t kTradeCooldown = 1;      // updates between trades
  static constexpr int kFollowRadius = 3;            // settle radius for RAMP follow
  static constexpr int kEnemyPush = 4;               // tiles to bias away from rivals
  static constexpr int kF2BatchRockets = 4;          // input batch staged at factory-2

  json::MapConfig config_;
  json::TradeConfig trade_;
  Market *market_{nullptr};

  Phase phase_{Phase::Ramp};
  Phase last_logged_phase_{Phase::Final}; // force a first log
  std::string last_trace_;                // last Trace() reason (rate-limit)
  bool sell_issued_{false};               // RP /sell fired -> arms SELL->BUY gate
  bool dump_cleared_{false};
  bool dump_posted_{false};
  bool dump_seen_resting_{false};         // dump bid observed on the book
  bool dump_done_{false};                 // dump bid filled (escrow released)
  Id dump_order_id_{0};

  ResourceId rp_id_{10};
  ResourceId steel_id_{6};
  ResourceId vib_id_{1};
  ResourceId currency_{0};
  int rp_recipe_{-1};
  int win_target_{20};
  int input_multiple_{1}; // MVP: buy exactly the quota; BT_INPUT_MULTIPLE>1 adds
                          // theft redundancy (e.g. 2 = inputs for 40 RP).
  int target_miners_{3};
  bool factory_follow_{true}; // RAMP: walk the factory to the mining centroid
  bool parallel_{false};      // BT_PARALLEL: 2nd factory parallelises FINAL crafts
  int cap_bots_{2};        // scouts built in FINAL to raise the holding cap
  int cap_bots_built_{0};

  std::unordered_map<BotId, Intent> intents_;
  std::unordered_map<BotId, uint64_t> cooldown_until_;
  std::unordered_set<Id> resting_orders_; // our unfilled remainders to cancel
};

} // namespace miningbots::client

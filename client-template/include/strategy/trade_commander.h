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
  }

  void Tick(World &world, std::vector<Bot> &bots) {
    if (world.factory_id == 0)
      return; // no factory yet — wait for first bot_updates

    std::unordered_map<BotId, Bot *> actors;
    for (auto &b : bots)
      actors[b.bot_id_] = &b;

    AdvancePhase(world);
    if (phase_ != last_logged_phase_) {
      SPDLOG_INFO("bigtrader: phase = {} (granite={}, rp={})", PhaseName(phase_),
                  world.FactoryHolding(currency_), world.FactoryHolding(rp_id_));
      last_logged_phase_ = phase_;
    }

    DriveFactory(world, actors);
    if (phase_ == Phase::Ramp || phase_ == Phase::FirstRp)
      DriveMiners(world, actors);
  }

private:
  // ======================================================================
  //  Phase machine
  // ======================================================================

  void AdvancePhase(const World &world) {
    int granite = world.FactoryHolding(currency_);
    int rp = world.FactoryHolding(rp_id_);
    auto bump = [&](Phase p) { if ((int)p > (int)phase_) phase_ = p; };

    if (MarketOpen())
      bump(Phase::FirstRp);
    if (rp >= 1 || sold_)
      bump(Phase::Sell);
    if (granite >= kWindfallThreshold) { // the RP sale landed
      sold_ = true;
      bump(Phase::BuyInputs);
    }
    if (phase_ == Phase::BuyInputs && InputsReady(world, win_target_ * input_multiple_))
      bump(Phase::Dump);
    if (phase_ >= Phase::Dump && sold_ && granite < kWindfallThreshold / 10)
      bump(Phase::Final);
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
    case Phase::Ramp:      FactoryRamp(world, f); break;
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

  void FactoryFirstRp(World &world, Bot &f) {
    if (HasInputsFor(world, 1)) { // all 5 inputs present → craft the RP
      if (CanCraftRp(world))
        IssueJob(f, world, f.Craft(rp_recipe_), "craft first RP");
      else
        Trace(fmt::format("FIRST_RP wait: have inputs, energy {} < craft cost",
                          FactoryEnergy(world)));
      return;
    }
    int granite = world.FactoryHolding(currency_);
    // INCREMENTAL: buy a missing intermediate we can afford AND fill against the
    // LIVE book right now (cheapest such first). Loop ALL inputs — never bail on
    // a single unbuyable one. (The old code returned after the cheapest pick even
    // when its fillable qty was 0 → permanent no-op: the FIRST_RP stall.)
    const json::CraftRecipe *r = config_.RecipeOf(rp_id_);
    std::optional<InputBuy> pick;
    int pick_lim = 0, pick_unit = INT_MAX;
    if (r)
      for (const auto &in : r->inputs) {
        int need = in.amount - world.FactoryHolding(in.id);
        if (need <= 0)
          continue;
        int unit = AskPrice(in.id).value_or(BuyLimit(in.id));
        if ((long)need * (unit + unit / 10) > granite)
          continue; // can't afford this one yet (+10% drift headroom)
        int lim = BuyLimit(in.id);
        int qty = FillableBuyQty(in.id, lim, need);
        if (qty > 0 && unit < pick_unit) {
          pick_unit = unit;
          pick = InputBuy{in.id, qty};
          pick_lim = lim;
        }
      }
    if (pick) {
      Trace(fmt::format("FIRST_RP buy input {} x{} @ {}", pick->id, pick->qty,
                        pick_lim));
      IssueTrade(f, world, f.Buy(pick->id, pick->qty, pick_lim),
                 "buy first-RP input");
      return;
    }
    // Nothing buyable (unaffordable, or no live ask liquidity) → top up granite
    // by selling a spare raw into live bids, sized to bid liquidity (no escrow).
    if (auto s = RawToSell(world)) {
      Trace(fmt::format("FIRST_RP sell raw {} x{} for granite", s->id, s->qty));
      IssueTrade(f, world, f.Sell(s->id, s->qty, SellLimit(s->id)),
                 "sell raw for granite");
      return;
    }
    // Nothing to buy AND nothing to sell → genuinely waiting on miners. The
    // trace tells buggy-from-stalled apart: a healthy /trades book here with
    // askqty<=0 means the strategy thread reads an empty book (wiring), not us.
    Trace(fmt::format("FIRST_RP wait: granite={}, no buyable input, no sellable "
                      "raw (steel ask={}, askqty={})",
                      granite, AskPrice(steel_id_).value_or(-1),
                      market_ ? market_->AskQtyUpTo(steel_id_, BuyLimit(steel_id_))
                              : -1));
  }

  void FactorySell(World &world, Bot &f) {
    // Sell only into a live RP bid — fills at the bid (~600k), never rests our
    // one Rocket Part at a guessed floor.
    if (world.FactoryHolding(rp_id_) >= 1) {
      int lim = SellLimit(rp_id_);
      int qty = FillableSellQty(rp_id_, lim, 1);
      if (qty > 0)
        IssueTrade(f, world, f.Sell(rp_id_, qty, lim), "sell rocket part");
    }
  }

  void FactoryBuyInputs(World &world, Bot &f) {
    int target = win_target_ * input_multiple_;
    if (auto in = NextInputToBuy(world, target); in) {
      int lim = BuyLimit(in->id);
      // Buy only what the book can fill right now — the rest comes next refresh.
      // Never oversize past liquidity (the remainder would rest and escrow-tax us).
      int qty = FillableBuyQty(in->id, lim, in->amount);
      if (qty > 0)
        IssueTrade(f, world, f.Buy(in->id, qty, lim), "buy bulk input");
    }
  }

  void FactoryDump(World &world, Bot &f) {
    int granite = world.FactoryHolding(currency_);
    if (granite < kWindfallThreshold / 10)
      return; // effectively dumped already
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
    StampCooldown(f.bot_id_, world);
    SPDLOG_INFO("bigtrader: dump bid 1 Vib @ {} -> order {}", price, dump_order_id_);
  }

  void FactoryFinal(World &world, Bot &f) {
    if (world.FactoryHolding(rp_id_) >= win_target_)
      return; // win imminent — server will send kEndInWin
    if (HasInputsFor(world, 1) && CanCraftRp(world))
      IssueJob(f, world, f.Craft(rp_recipe_), "craft rocket part");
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
  static constexpr int kWindfallThreshold = 100000;  // "the RP sale landed"
  static constexpr int kDumpBuffer = 1000;           // granite left after dump
  static constexpr uint64_t kTradeCooldown = 4;      // updates between trades

  json::MapConfig config_;
  json::TradeConfig trade_;
  Market *market_{nullptr};

  Phase phase_{Phase::Ramp};
  Phase last_logged_phase_{Phase::Final}; // force a first log
  std::string last_trace_;                // last Trace() reason (rate-limit)
  bool sold_{false};
  bool dump_cleared_{false};
  bool dump_posted_{false};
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

  std::unordered_map<BotId, Intent> intents_;
  std::unordered_map<BotId, uint64_t> cooldown_until_;
  std::unordered_set<Id> resting_orders_; // our unfilled remainders to cancel
};

} // namespace miningbots::client

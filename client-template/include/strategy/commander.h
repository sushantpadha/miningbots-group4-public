#pragma once

// Commander (Run 2 supply-chain overhaul). Assigns intents to idle bots, drives
// the per-tick execution loop, and owns ALL top-level transitions. Holds the
// reservation tables (mine tiles, scan centers) and the per-tick production
// plan (production.h) that re-bases every decision onto supply-chain demand:
//
//   raws → craft intermediates at the factory → craft Rocket Parts → win.
//
// The phase machine drives the user's strategy:
//   Bootstrap — mine the raws that feed the first Advanced Miners + Haulers
//               (+ a Scout); craft those intermediates; build that fleet.
//   Expand    — mine the full net-demand (incl. tier-2 Silicon, advanced miners
//               only); Haulers run as mobile depots; the factory crafts up the
//               chain; relocate toward the demand when it pays off.
//   Converge  — everything delivers to the factory; the factory crafts the
//               remaining Rocket Parts; mining only resumes on a shortfall.
//
// Per-bot control state = `intents_` + `bot_active_job_`. Actor pointers are
// rebuilt each tick from the `bots` vector (which may reallocate as new bots
// are built), so we never cache a dangling Bot*. The factory is mobile this
// time (E4): the Static policy is replaced by a conservative relocate trigger.

#include "base_client/bot.h"
#include "base_types.h"
#include "json/trade_config.h"
#include "base_client/trade_breaker.h"
#include "bot_intent.h"
#include "json/job_status.h"
#include "json/variant.h"
#include "pathing.h"
#include "production.h"
#include "strategy_params.h"
#include "world.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <spdlog/spdlog.h>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace miningbots::client {

// Discount on the theoretical energy-limited mining rate, accounting for travel
// + transfer + contention. Used only by the build EV gate.
inline constexpr double kBuildEfficiency = 0.5;

// Test peer: grants the unit tests access to the private decision methods.
struct CommanderPeer;

class Commander {
public:
  enum class Phase { Bootstrap, Expand, Converge };

  explicit Commander(const json::MapConfig &config,
                     const json::TradeConfig &trade_config = {})
      : config_(config), trade_config_(trade_config),
        params_(StrategyParams::Derive(config)) {
    targets_.advanced_miners = params_.target_advanced_miners;
    targets_.basic_miners = params_.target_basic_miners;
    targets_.haulers = params_.target_haulers;
    targets_.scouts = params_.target_scouts;
    targets_.extra_factories = params_.target_extra_factories;
    // Recipe ids in CONSUMER-before-producer order (Rocket Part before Steel):
    // the scheduler walks this and crafts the highest-tier product whose inputs
    // are already on hand, "pulling" Steel through into Composite/Rocket instead
    // of stockpiling Steel forever (which starved Composite → advanced miners).
    auto order = detail::CraftOrder(config_); // consumers first
    for (ResourceId out : order)
      for (int i = 0; i < (int)config_.craft_recipes.size(); ++i)
        if (config_.craft_recipes[i].output_id == out)
          craft_order_.push_back(i);
  }

  void Tick(World &world, std::vector<Bot> &bots) {
    std::unordered_map<BotId, Bot *> actors;
    for (auto &b : bots)
      actors[b.bot_id_] = &b;

    ReconcileCancellations(world);
    PruneStaleMineReservations(world);
    PruneStaleScanReservations(world);
    if (relocate_cd_ > 0)
      --relocate_cd_;

    Nav factory_nav =
        world.factory_id != 0 ? BfsTwoPass(world.factory_pos, world) : Nav{};
    plan_ = BuildProductionPlan(world, targets_);
    // Chain-started latch: true once the factory has ever held ANY crafted good
    // (Steel..Rocket, ids 6-10). A healthy ramp trips this within ~200 ticks (it
    // crafts Steel almost immediately); a spawn that NEVER trips it is hard-
    // blocked on a missing raw. Used by HardBlockedRaw to force exploration only
    // in that genuine stuck state (never during a normal ramp). Latch, not a
    // live check, so a transient "0 intermediates held" mid-craft can't reset it.
    if (!chain_started_ && world.factory_id != 0)
      for (ResourceId g = 6; g <= 10; ++g)
        if (world.FactoryHolding(g) > 0) { chain_started_ = true; break; }
    MaybeScaleHaulers(world);
    RampScaleMiners(world);
    // Monotonic: the phase only ever advances (Bootstrap → Expand → Converge),
    // never regresses — this is what kills the Bootstrap↔Converge oscillation
    // that came from net-demand briefly dipping to 0 as cargo moved in flight.
    Phase derived = DerivePhase(world, factory_nav);
    if ((int)derived > (int)phase_floor_)
      phase_floor_ = derived;
    Phase phase = phase_floor_;
    if (phase != last_logged_phase_) {
      SPDLOG_INFO("commander: phase = {}", PhaseName(phase));
      last_logged_phase_ = phase;
    }

    for (auto &[id, state] : world.our_bots) {
      // Stall watchdog (progress tracking). A bot is making progress if it moved
      // this update, holds a live server job, or its executor is actively engaged
      // (recharging/issuing). We stamp the last-progress seq here; a bot that goes
      // many updates with NO progress is wedged and gets force-unstuck below. This
      // can never perturb a healthy bot — it only fires when PickGoal also finds
      // nothing for the bot to do.
      bool moved = !last_pos_.count(id) || !(last_pos_.at(id) == state.position);
      last_pos_[id] = state.position;
      if (state.job_id != 0) {
        progress_seq_[id] = world.update_seq();
        continue; // bot busy (server truth)
      }
      // Back off a bot the server just told us is busy (kBotAlreadyHasJob): our
      // cached job_id lagged. Re-issuing every update spammed the same Move/Mine
      // (e.g. 56× Move(10,43)) and burned the bot's turn. Wait a few updates for
      // the real job_id to land instead.
      if (world.update_seq() < busy_until_seq_[id])
        continue;
      auto ait = actors.find(id);
      if (ait == actors.end())
        continue;
      Bot *actor = ait->second;
      Intent &intent = intents_[id];

      Step step = ExecuteIntent(intent, state, *actor, world);
      if (step == Step::Done)
        intent = IntentIdle{};
      // moving, posting an action, or recharging on a live plan all count as
      // progress — only a truly do-nothing bot lets the clock run out.
      // IntentIdle → Step::Waiting must NOT stamp: a bot with no plan is exactly
      // the stall case we want to detect. Only recharging WITH a live plan counts.
      bool has_plan = !std::holds_alternative<IntentIdle>(intent);
      if (moved || step == Step::Issued || (step == Step::Waiting && has_plan))
        progress_seq_[id] = world.update_seq();

      if (std::holds_alternative<IntentIdle>(intent)) {
        intent = PickGoal(id, state, world, phase, factory_nav);
        // Escape hatch: the full goal ladder found NOTHING and this bot has been
        // frozen in place (no move, no job, not recharging) for a whole window —
        // it is wedged (walled into a pocket, boxed by freshly-found walls, or
        // out of reachable work). Force a move so a mining bot can never sit
        // frozen and stop working. The factory is exempt (it idles to recharge
        // for crafting, which is correct).
        if (std::holds_alternative<IntentIdle>(intent) &&
            state.variant != json::Variant::kFactoryBot &&
            world.update_seq() - progress_seq_[id] >= kStallWindow)
          intent = ForceUnstick(id, state, world);
        if (!std::holds_alternative<IntentIdle>(intent)) {
          Step st2 = ExecuteIntent(intent, state, *actor, world);
          if (st2 == Step::Done)
            intent = IntentIdle{};
          else
            progress_seq_[id] = world.update_seq(); // a fresh plan is engaged
        }
      }
      if (state.server_busy) {
        intent = IntentIdle{};                          // drop the doomed plan
        busy_until_seq_[id] = world.update_seq() + 5;   // quiet through server lag
      }
    }
  }

private:
  struct MineTarget {
    json::Position tile;
    json::Position approach;
    ResourceId resource_id;
    int tile_amount;
  };

  // ======================================================================
  //  Phase & reachability
  // ======================================================================

  // Known mass of `id` on tiles with a factory-reachable adjacent approach —
  // mass we could actually haul home.
  int KnownReachableMass(ResourceId id, const World &world,
                         const Nav &factory_nav) const {
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    int mass = 0;
    for (const auto &[pos, chunks] : world.resource_tiles) {
      bool reachable = false;
      for (int k = 0; k < 4 && !reachable; ++k) {
        json::Position a{(Kilometer)(pos.x + dx[k]), (Kilometer)(pos.y + dy[k])};
        if (world.InBounds(a.x, a.y) && factory_nav.reached(a))
          reachable = true;
      }
      if (!reachable)
        continue;
      for (const auto &c : chunks)
        if (c.id == id && c.amount > 0)
          mass += c.amount;
    }
    return mass;
  }

  // Total kg of raw still worth mining (net of factory stock + cargo in flight).
  int RawNetDemandTotal(const World &world) const {
    int total = 0;
    for (ResourceId id : world.tracked_resources)
      total += plan_.NetDemand(id);
    return total;
  }

  Phase DerivePhase(const World &world, const Nav &factory_nav) const {
    (void)factory_nav;
    // Run-1 fallback: no crafting. Behave like the old aggressive harvester.
    if (!world.IsRun2())
      return RawNetDemandTotal(world) > 0 ? Phase::Expand : Phase::Converge;

    int adv = world.CountVariant(json::Variant::kAdvancedMinerBot);
    bool fleet_ready = adv >= targets_.advanced_miners; // haulers disabled

    // Converge (craft it out, stop building) only once the advanced fleet is up
    // AND there is nothing left worth mining — otherwise keep mining/building.
    // The monotonic latch in Tick() means we never fall back out of these.
    if (fleet_ready && RawNetDemandTotal(world) <= 0)
      return Phase::Converge;
    if (fleet_ready)
      return Phase::Expand;
    return Phase::Bootstrap;
  }

  static const char *PhaseName(Phase p) {
    switch (p) {
    case Phase::Bootstrap:
      return "Bootstrap";
    case Phase::Expand:
      return "Expand";
    case Phase::Converge:
      return "Converge";
    }
    return "?";
  }

#include "mine_priority.inc" // Mining priority (scarcity/cost-weighted)
  // ======================================================================
  //  Goal selection
  // ======================================================================

  Intent PickGoal(BotId id, const BotState &state, World &world, Phase phase,
                  const Nav &factory_nav) {
    switch (state.variant) {
    case json::Variant::kFactoryBot:
      return PickFactoryGoal(id, state, world, phase, factory_nav);
    case json::Variant::kHaulerBot:
      return PickHaulerGoal(id, state, world, phase);
    case json::Variant::kScoutBot:
      return PickScoutGoal(id, state, world);
    default: // mining bot / advanced miner
      return PickMinerGoal(id, state, world, phase, factory_nav);
    }
  }

  // Market holding cap = base + per_bot × (our NON-factory bot count). Factory
  // bots do not raise it (per game.md). 0 if no trade_config (then uncapped).
  int HoldingCap(const World &world) const {
    int nonfactory = 0;
    for (const auto &[bid, st] : world.our_bots)
      if (st.variant != json::Variant::kFactoryBot)
        ++nonfactory;
    return trade_config_.market_holding_cap_base +
           trade_config_.market_holding_cap_per_bot * nonfactory;
  }

  // Total holdings the tax sees: every resource unit across ALL our bots' cargo.
  // (Escrow is ignored — irrelevant when not trading.)
  int TotalHoldings(const World &world) const {
    int total = 0;
    for (const auto &[bid, st] : world.our_bots)
      for (const auto &c : st.cargo)
        if (c.amount > 0)
          total += c.amount;
    return total;
  }

  // True when holdings are deep enough over the cap that the regen tax is
  // SERIOUSLY biting (spiral territory) — stop BULK stockpiling and let the
  // factory craft the backlog down. Threshold is a MULTIPLE of the cap (not the
  // cap itself): throttling exactly at the cap punished normal play (+41% — a
  // well-paced spawn naturally sits near the cap while crafting keeps up), but a
  // runaway spawn (resources close → over-mines → holdings 3× cap → regen ~0 →
  // 0 rockets) needs catching. holding_throttle_factor sets where "runaway"
  // begins (default 1.3× cap ≈ regen already cut to ~70%).
  bool HoldingsAtCap(const World &world) const {
    if (!params_.holding_aware)
      return false;
    int cap = HoldingCap(world);
    return cap > 0 &&
           TotalHoldings(world) >= (int)(cap * params_.holding_throttle_factor);
  }

  // The chain is HARD-BLOCKED when we have never crafted a single intermediate
  // (chain_started_ false), are well past the ramp, and a raw the chain needs has
  // NEVER been seen anywhere on the map. Mining commons can't help — the miners
  // must EXPLORE to find the missing raw. Trigger is progress-based (chain never
  // started), NOT holdings-based: a holdings trigger fired during normal ramp
  // (commons spike transiently) and cost +40%, whereas a healthy ramp ALWAYS
  // crafts Steel within ~200 ticks → chain_started_ trips → this never fires.
  // Returns the blocking raw id, or -1.
  ResourceId HardBlockedRaw(const World &world) const {
    if (!params_.hard_block_explore || chain_started_ || world.factory_id == 0)
      return -1;
    if (world.update_seq() < kHardBlockSeq)
      return -1; // give the ramp time to craft its first intermediate
    for (ResourceId id : world.tracked_resources) {
      if (world.ResourceTier(id) == 0)
        continue; // crafted good, not a raw
      if (plan_.NetDemand(id) > 0 && world.FactoryHolding(id) == 0 &&
          world.KnownMass(id) == 0)
        return id; // needed, none held, never seen anywhere → go find it
    }
    return -1;
  }

  Intent PickMinerGoal(BotId id, const BotState &state, World &world,
                       Phase phase, const Nav &factory_nav) {
    Nav nav = BfsTwoPass(state.position, world); // one BFS per bot per tick (E3)
    int carried = TotalCargo(state);
    int trip = world.config().action_transfer_amount_per_interval;
    json::Variant v = state.variant;

    auto priority = PriorityResource(world, factory_nav);
    auto scarce = ScarceResources(world, factory_nav);

    // Every mine predicate is tier-gated so only advanced miners select Silicon.
    auto tier_ok = [&](ResourceId r) { return CanMineResource(world, v, r); };
    // Tier-2 raws (e.g. Silicon) can ONLY be mined by advanced miners, and they
    // gate the whole upper supply chain (Circuit/Reactor Core → Rocket Part, and
    // Circuit → Haulers). Steer the scarce tier-2-capable bots straight at them
    // instead of letting them grab nearby tier-1 any MiningBot could handle.
    auto pred_tier2 = [&](ResourceId r) { return tier_ok(r) && world.ResourceTier(r) >= 2; };
    // Factory-fund: while saving for the first refinery, every miner that is not
    // currently fetching Silicon dumps into the factory's cost raw (Vibranium,
    // then Adamantite) so its 400-Vibranium price actually banks.
    auto fund = FactoryFundResource(world);
    bool funder = IsDesignatedFunder(id, world);
    auto pred_fund = [&](ResourceId r) {
      return tier_ok(r) && funder && fund && r == *fund;
    };
    auto pred_scarce = [&](ResourceId r) { return tier_ok(r) && scarce.count(r) > 0; };
    auto pred_priority = [&](ResourceId r) { return tier_ok(r) && priority && r == *priority; };
    auto pred_any = [&](ResourceId r) { return tier_ok(r); };

    auto try_mine = [&](const std::function<bool(ResourceId)> &pred) -> Intent {
      return TryMine(id, state, world, nav, pred);
    };
    // Fund the refinery: mine the factory's cost raw past the supply-chain cap
    // (we need 400 Vibranium, far above what the rocket chain alone demands).
    auto try_fund = [&]() -> Intent {
      return TryMine(id, state, world, nav, pred_fund, /*ignore_demand=*/true);
    };
    // Stockpile: when nothing is demand-driven, keep mining the nearest resource
    // we can reach anyway (ignore the supply-chain cap) so miners never idle
    // while the factories are busy crafting — the factories always have feed.
    auto stockpile = [&]() -> Intent {
      return TryMine(id, state, world, nav, pred_any, /*ignore_demand=*/true,
                     /*balance=*/true);
    };
    // Endgame surplus-builder: when we want an opportunistic 2nd factory but
    // can't yet afford it, spare miners stockpile its dominant cost raw
    // (Vibranium). Uses only idle capacity (this rung sits below all demand
    // mining), so it never starves the rocket chain — it just converts the
    // assembler's energy-bound idle time into the Vibranium that funds the
    // factory that then parallelises the crunch.
    auto stockpile_factory_raw = [&]() -> Intent {
      if (!OpportunisticFactoryWanted(world))
        return IntentIdle{};
      ResourceId want = FactoryDominantCostRaw();
      auto pred_factory_raw = [&](ResourceId r) {
        return CanMineResource(world, v, r) && r == want;
      };
      return TryMine(id, state, world, nav, pred_factory_raw, /*ignore_demand=*/true);
    };
    auto scout = [&]() -> Intent { return MakeScouting(id, state, world, nav); };
    auto dig = [&](const std::function<bool(ResourceId)> &pred) -> Intent {
      return TryDig(id, state, world, nav, pred);
    };
    // Regroup: stranded (nothing minable/diggable/scannable reachable from here)
    // — head back toward the factory so we can re-path to the resource field,
    // instead of freezing idle in a dead-end corner (the supply-stall bug).
    auto regroup = [&]() -> Intent {
      if (world.factory_id == 0 ||
          detail::WithinDist(state.position, world.factory_pos, 4))
        return IntentIdle{};
      MovementPlan route = BuildMovementPlan(nav, world.factory_pos, world);
      if (route.empty())
        if (auto t = NearestReachableTo(nav, world, world.factory_pos))
          route = BuildMovementPlan(nav, *t, world);
      if (route.empty())
        return IntentIdle{};
      IntentRelocating r;
      r.dest = route.destination();
      r.route = std::move(route);
      return r;
    };
    auto deliver_if = [&](int threshold) -> Intent {
      if (carried >= threshold)
        if (auto d = MakeDelivering(id, state, world, nav))
          return *d;
      return IntentIdle{};
    };

    auto non_idle = [](const Intent &i) {
      return !std::holds_alternative<IntentIdle>(i);
    };

    // Balance-demand mining: top up the LOWEST-held raw that the chain still
    // needs (NetDemand>0). Unlike stockpile() it is demand-gated (never over-
    // mines past the chain's need) and unlike nearest-first it skips whatever is
    // already piled up — so it feeds the depleted bulk raw (e.g. Copper) without
    // adding to a granite/vibranium mountain.
    auto try_mine_balance = [&]() -> Intent {
      return TryMine(id, state, world, nav, pred_any, /*ignore_demand=*/false,
                     /*balance=*/true);
    };
    // Holding-tax throttle: at/over the cap, every bot's energy regen is cut (zero
    // at 400% over — a death spiral as over-mined raws pile up and crafting stalls).
    // So STOP bulk stockpiling (ignore-demand nearest mining) — but keep feeding
    // the chain just-in-time via balance-demand mining, which tops up only the
    // most-depleted still-needed raw and skips the existing pile. Holdings stay
    // near the cap, regen stays full, and the factory crafts the backlog down.
    // (Delivery never changes total holdings — both bots are ours — so it's free.)
    std::vector<std::function<Intent()>> ladder;
    // Hard-block recovery: chain never started + a needed raw never seen → stop
    // mining useless commons, EXPLORE the frontier to find the blocker. Still
    // delivers and grabs any reachable tier-2/scarce raw; scout() uses the
    // unknown-biased BestScanCenter. Fires only in the genuine stuck state.
    if (HardBlockedRaw(world) >= 0 && phase != Phase::Converge) {
      ladder = {[&] { return deliver_if(1); },
                [&] { return try_mine(pred_tier2); },
                [&] { return try_mine(pred_scarce); },
                [&] { return scout(); },
                [&] { return dig(pred_scarce); },
                [&] { return regroup(); }};
      for (auto &step : ladder) {
        Intent i = step();
        if (non_idle(i))
          return i;
      }
      return IntentIdle{};
    }
    if (HoldingsAtCap(world) && phase != Phase::Converge) {
      ladder = {[&] { return deliver_if(1); },
                [&] { return try_mine(pred_tier2); },
                [&] { return try_mine(pred_scarce); },
                [&] { return try_mine_balance(); },
                [&] { return dig(pred_tier2); },
                [&] { return dig(pred_scarce); },
                [&] { return scout(); },
                [&] { return regroup(); }};
      for (auto &step : ladder) {
        Intent i = step();
        if (non_idle(i))
          return i;
      }
      return IntentIdle{};
    }
    if (phase == Phase::Bootstrap) {
      ladder = {[&] { return deliver_if(trip); },
                [&] { return try_mine(pred_tier2); },
                [&] { return try_fund(); }, // bank the refinery's 400 Vibranium
                [&] { return try_mine(pred_scarce); },
                [&] { return try_mine(pred_priority); },
                [&] { return try_mine(pred_any); },
                [&] { return deliver_if(1); },
                [&] { return dig(pred_tier2); },
                [&] { return dig(pred_scarce); },
                [&] { return dig(pred_any); },
                // Explore BEFORE stockpiling: if we can't reach a needed resource
                // (the known rare Unobtanium/Vibranium tiles are mined out), go
                // reveal new deposits rather than over-mining common raws.
                [&] { return scout(); },
                [&] { return stockpile(); },
                [&] { return regroup(); }}; // un-strand idle miners
    } else if (phase == Phase::Expand) {
      ladder = {[&] { return deliver_if(trip); },
                [&] { return try_mine(pred_tier2); },
                [&] { return try_fund(); }, // bank the refinery's 400 Vibranium
                [&] { return try_mine(pred_scarce); },
                [&] { return try_mine(pred_priority); },
                [&] { return try_mine(pred_any); },
                [&] { return deliver_if(1); },
                [&] { return dig(pred_tier2); },
                [&] { return dig(pred_scarce); },
                [&] { return dig(pred_any); },
                // Explore BEFORE stockpiling: if we can't reach a needed resource
                // (the known rare Unobtanium/Vibranium tiles are mined out), go
                // reveal new deposits rather than over-mining common raws.
                [&] { return scout(); },
                // Spare capacity banks Vibranium toward an opportunistic 2nd
                // factory (endgame only); falls through to generic stockpile.
                [&] { return stockpile_factory_raw(); },
                [&] { return stockpile(); },
                [&] { return regroup(); }}; // un-strand idle miners
    } else { // Converge — get everything home; only mine a genuine shortfall.
      ladder = {[&] { return deliver_if(1); },
                [&] { return try_mine(pred_scarce); },
                [&] { return try_mine(pred_any); },
                [&] { return dig(pred_any); },
                [&] { return scout(); }};
    }

    for (auto &step : ladder) {
      Intent i = step();
      if (non_idle(i))
        return i;
    }
    return IntentIdle{};
  }

  Intent PickFactoryGoal(BotId id, const BotState &state, World &world,
                         Phase phase, const Nav &factory_nav) {
    // Only the assembler builds bots, crafts Rocket Parts, and holds the win.
    // Extra factories are refineries: parallel intermediate crafting + handoff.
    if (world.assembler_id != 0 && id != world.assembler_id)
      return PickRefineryGoal(id, state, world);
    // Crafting/building come FIRST — the factory's energy belongs to production.
    // 1. Build the next bot we can afford (intermediates on hand).
    if (auto v = WantBuild(world, phase)) {
      SPDLOG_INFO("commander: factory → Build {}", json::VariantName(*v));
      IntentBuildingBot b;
      b.variant = *v;
      return b;
    }
    // Run 3: top up scarce chain raws from the market with granite (money) before
    // they hit zero — pre-empts the raw-starvation stalls, and spends granite so
    // we stay under the holding cap. See MaybeTrade.
    if (auto t = MaybeTrade(world)) {
      const auto &tr = std::get<IntentTrade>(*t);
      SPDLOG_INFO("commander: factory → {} {}x r={} @{}", tr.is_buy ? "BUY" : "SELL",
                  tr.quantity, tr.resource_id, tr.limit_price);
      return *t;
    }
    // 2. Craft. While the (small) advanced-miner fleet is still owed, craft
    //    toward THAT build's bill of materials so we actually bank the 10 Steel +
    //    10 Composite to build it — Silicon (and thus the whole rocket chain)
    //    can't start until the advanced miners exist.
    bool bank = false;
    std::optional<int> recipe;
    if (PendingBuildTarget(world))
      recipe = CraftTowardBuild(world, bank);
    // Once the fleet is up, drive crafting from the Rocket Part DOWN: make the
    // deepest missing prerequisite of the next Rocket. This balances the rocket
    // inputs in lockstep (a Circuit AND a Reactor for each Rocket). The old
    // greedy "first feasible in-demand recipe" (PickCraftRecipe) instead drained
    // ONE sibling: Reactor Core was always feasible and listed first, so it was
    // picked every tick and Circuit was NEVER crafted → 0 Rockets despite ample
    // Vibranium/Silicon (the g3 zero-rocket bug). CraftToProduce also ignores the
    // global intermediate netting, so a stranded Composite can't deadlock it.
    // Gate on GROUND TRUTH (finals still owed), NOT plan_.NetDemand(Rocket): the
    // InFlight netting can falsely zero NetDemand(Rocket) at the last unit (e.g.
    // 19/20 held) → CraftToProduce is skipped, the greedy fallback crafts a stray
    // Circuit, then idles with full energy and ample raws → stuck at 19 forever.
    else if (RemainingFinals(world) > 0)
      recipe = CraftToProduce(world, FinalGoodId(), FactoryEnergy(world), bank);
    // Fallback: rocket chain raw-starved (a needed raw not yet mined) → keep the
    // factory useful by crafting any other feasible in-demand intermediate rather
    // than idling (e.g. bank Steel while waiting on Silicon).
    if (!recipe && !bank)
      recipe = PickCraftRecipe(world);
    if (recipe) {
      SPDLOG_INFO("commander: factory → Craft recipe {} ({})", *recipe,
                  config_.craft_recipes[*recipe].name);
      IntentCrafting c;
      c.recipe_id = *recipe;
      return c;
    }
    // 2b. If the next craft is ready but for energy, idle and recharge — do NOT
    //     scout/relocate, which would burn the energy we need to bank for it.
    if (bank || ShouldBankEnergyForCraft(world))
      return IntentIdle{};
    // 3. Only NOW consider relocating: there is nothing to build or craft this
    //    tick, and we keep energy near full so the move never starves the next
    //    craft (spending build/craft energy on moves was the "bad issue").
    int reloc_frac = params_.relocate_energy_frac;
    // relocate_early: on a far-spawn map the whole field is distant; relocating
    // the assembler toward it BEFORE the crunch (no Rocket Part yet) pays off on
    // every later haul. Use a lower energy floor pre-crunch so the move can fire;
    // once a Rocket Part exists we revert to the conservative 90% floor and the
    // crunch freezes the factory in place.
    if (params_.relocate_early && world.FactoryHolding(FinalGoodId()) == 0)
      reloc_frac = std::min(reloc_frac, 50);
    int e_floor = world.config().max_bot_energy * reloc_frac / 100;
    if ((int)state.energy >= e_floor) {
      if (auto dest = ShouldRelocateFactory(world, phase, factory_nav)) {
        MovementPlan route = BuildMovementPlan(factory_nav, *dest, world);
        if (!route.empty()) {
          relocate_cd_ = params_.relocate_cooldown;
          SPDLOG_INFO("commander: factory → Relocating ({},{}) {} segs", dest->x,
                      dest->y, route.segments.size());
          IntentRelocating r;
          r.dest = *dest;
          r.route = std::move(route);
          return r;
        }
      }
    }
    // 4. Nothing to do this tick — hold position and recharge. Do NOT wander off
    //    to scan: that burns movement+scan energy the next craft needs, and the
    //    miners already reveal the map as they explore to mine.
    return IntentIdle{};
  }

  // Reactive haul scaling. The flat 1-miner default wins on compact maps, but a
  // boxed/distant spawn can put the rocket chain's binding tier-1 raw (Unobtanium
  // — 1 per Reactor Core) on a supply line one miner can't keep full → the
  // assembler stalls (observed: stuck at 14, Unob starved, while Granite/Silicon
  // overstocked; and chronic Unob=1-4 dragging k10 to 6380).
  //
  // The precise starvation signal is NOT "a raw == 0" (healthy crunches flicker
  // through 0 just-in-time). It is: the assembler WANTS the next Rocket, has the
  // ENERGY to craft, but CraftToProduce is blocked on a missing RAW — i.e. it
  // returns nullopt with bank==false. When that holds continuously past the ramp
  // for a sustained window, one miner isn't keeping the supply line full → add a
  // plain miner for haul redundancy. Monotonic + capped, so a healthy map (where
  // the assembler keeps crafting) never leaves basic_miners=1.
  void MaybeScaleHaulers(const World &world) {
    if (!world.IsRun2() || world.factory_id == 0)
      return;
    if (world.CountVariant(json::Variant::kAdvancedMinerBot) < 1)
      return; // still ramping — raws are legitimately lean here
    if (RemainingFinals(world) <= 0 || world.FactoryHolding(FinalGoodId()) < 1)
      return; // won, or no Rocket yet (ramp) — not a crunch starvation
    bool bank = false;
    auto recipe = CraftToProduce(world, FinalGoodId(), FactoryEnergy(world), bank);
    bool raw_blocked = !recipe && !bank; // can't craft, and NOT just energy-banking
    uint64_t seq = world.update_seq();
    if (!raw_blocked) {
      starve_since_seq_ = 0;
      return;
    }
    if (starve_since_seq_ == 0) {
      starve_since_seq_ = seq; // starvation just began — start the clock
      return;
    }
    constexpr uint64_t kStarveWindow = 200; // server ticks of CONTINUOUS raw-block
    int cap = std::min(3, params_.max_miners_hard);
    if (seq - starve_since_seq_ >= kStarveWindow && targets_.basic_miners < cap) {
      ++targets_.basic_miners;
      starve_since_seq_ = seq; // require another full window before the next bump
      SPDLOG_INFO("commander: rocket chain raw-blocked ≥{} ticks → basic_miners={}",
                  kStarveWindow, targets_.basic_miners);
    }
  }

  // Ramp-phase sibling of MaybeScaleHaulers. BEFORE the first advanced miner
  // exists, the lone basic miner can fail to haul the adv miner's build inputs
  // (the Steel raws + Vibranium for Composite) fast enough on a spread-out spawn —
  // the factory then sits idle most of the ramp and the adv miner is funded
  // extremely late (observed self-play: built tick ~2431 vs ~1093 on a compact
  // spawn → 6 rockets vs 20). When the factory is raw-blocked toward the pending
  // build for a sustained window, authorise ONE extra basic miner to be built
  // BEFORE the adv miner (cheap, ~50 Vibranium) to speed the haul. Compact spawns
  // fund the build quickly and never trip this, so steady state stays at the
  // optimal single basic miner (no regression). Monotonic, capped at +1.
  void RampScaleMiners(const World &world) {
    if (!world.IsRun2() || world.factory_id == 0)
      return;
    if (start_basic_miners_ < 0)
      start_basic_miners_ = world.CountVariant(json::Variant::kMiningBot);
    if (world.CountVariant(json::Variant::kAdvancedMinerBot) >= 1) {
      ramp_starve_seq_ = 0;
      return; // ramp over — the advanced miner is up
    }
    auto pend = PendingBuildTarget(world);
    if (!pend || FactoryAffords(world, *pend)) {
      ramp_starve_seq_ = 0;
      return; // nothing pending, or affordable now (WantBuild builds it)
    }
    bool bank = false;
    auto recipe = CraftTowardBuild(world, bank);
    bool raw_blocked = !recipe && !bank; // can't craft toward build, not energy
    uint64_t seq = world.update_seq();
    // GRACE: a HEALTHY ramp is naturally raw-blocked early (the factory waits for
    // the lone miner to haul the first inputs) and builds the adv miner by ~1000
    // ticks. Only an ABNORMALLY slow ramp — still no adv miner well past that —
    // needs a helper. Without this the 250-tick block trips at ~tick 250 on EVERY
    // game and spuriously adds a 2nd basic miner that then slows the crunch
    // (observed solo: tripped@251, k20 4804 vs ~4058 floor). So don't even start
    // the clock until the grace deadline.
    constexpr uint64_t kRampGrace = 1300;
    if (!raw_blocked || seq < kRampGrace) {
      ramp_starve_seq_ = 0;
      return;
    }
    if (ramp_starve_seq_ == 0) {
      ramp_starve_seq_ = seq;
      return;
    }
    constexpr uint64_t kRampStarveWindow = 200; // continuous ticks past the grace
    if (seq - ramp_starve_seq_ >= kRampStarveWindow && ramp_help_miners_ < 1) {
      ++ramp_help_miners_;
      ++targets_.basic_miners;
      ramp_starve_seq_ = seq;
      SPDLOG_INFO("commander: ramp raw-starved ≥{} ticks → +1 ramp-help miner (basic_miners={})",
                  kRampStarveWindow, targets_.basic_miners);
    }
  }

  // Run 3 market: buy a scarce chain raw with granite instead of waiting for a
  // miner to haul it. Granite (id 0) is money and we mine it in bulk; the binding
  // raws (Unobtanium, and Silicon if buy_silicon) are cheap (≤12 g). Buying tops
  // up the chain just-in-time, kills the rare-raw stall, and spends granite so we
  // stay under the holding cap. Returns a buy IntentTrade, or nullopt.
  std::optional<Intent> MaybeTrade(const World &world) const {
    return MaybeTradeCargo(world, world.factory_cargo);
  }

  // Buy chain inputs paying with the granite in `cargo` (the assembler's
  // factory_cargo, or — in parallel_assembly — a refinery's own cargo). All the
  // "have"/"granite" checks read `cargo`, so each factory buys its OWN kit.
  std::optional<Intent>
  MaybeTradeCargo(const World &world,
                  const std::vector<json::ResourceChunk> &cargo) const {
    if (!params_.trading || trade_config_.market_initial_prices.empty())
      return std::nullopt;
    if (TradeBreaker::Dead())
      return std::nullopt; // market proved dead — stop trading, just mine/craft

    if (!world.IsRun2())
      return std::nullopt; // raws only matter once the chain is live
    int granite = HeldIn(cargo, 0);
    if (granite < 12)
      return std::nullopt; // no money to trade
    // MB_MARKET_PUMP exploit: buy the Rocket's DIRECT inputs (Circuit + Reactor
    // Core) outright instead of crafting them. The assembler's per-rocket
    // sub-assembly crafting is the documented throughput ceiling; buying those
    // sub-assemblies frees its energy for final assembly only → smaller times.
    // Aggressive limit (seed*3) jumps the NPC ask ladder fast and hikes the price,
    // denying rivals cheap intermediates. Priced before the raw loop so it wins.
    if (params_.market_pump && RemainingFinals(world) > 0) {
      int frid = RecipeIdFor(FinalGoodId());
      if (frid >= 0) {
        for (const auto &in : config_.craft_recipes[frid].inputs) {
          ResourceId rid = in.id;
          int seed = trade_config_.SeedPrice(rid);
          if (seed <= 0)
            continue; // not market-listed (e.g. a raw the miners already supply)
          int need = plan_.NetDemand(rid);
          if (need <= 0)
            continue;
          int have = HeldIn(cargo, rid);
          if (have >= std::min(need, in.amount * 2))
            continue; // keep ~2 assemblies' worth buffered, no more
          int limit = std::min(trade_config_.market_price_max,
                               std::max(2, seed * 3 + trade_config_.market_spread));
          int affordable = granite / std::max(1, limit);
          int qty = std::min({need, 10, affordable});
          if (qty <= 0)
            continue;
          IntentTrade t;
          t.resource_id = rid;
          t.quantity = qty;
          t.limit_price = limit;
          t.is_buy = true;
          return t;
        }
      }
    }
    // Buyable raws, most-binding first. Silicon only if we've opted to buy it
    // (else the advanced miner supplies it).
    static const ResourceId kBuyOrder[] = {3, 5, 1, 2, 4}; // Unob,Si,Vib,Adam,Cu
    for (ResourceId rid : kBuyOrder) {
      // silicon_assist buys ONLY Silicon (the adv miner + plain miners cover the
      // tier-1 raws far cheaper than the market would).
      if (params_.silicon_assist && rid != 5)
        continue;
      if (rid == 5 && !params_.buy_silicon && !params_.silicon_assist)
        continue;
      int seed = trade_config_.SeedPrice(rid);
      if (seed <= 0)
        continue;
      int need = plan_.NetDemand(rid);
      if (need <= 0)
        continue; // chain doesn't need more of this
      int have = HeldIn(cargo, rid);
      int buffer = std::min(need, 5); // only buy when critically low
      if (have >= buffer)
        continue;
      // Limit a bit above fair so we cross the NPC ask ladder (asks sit ~spread
      // above fair) without overpaying / over-escrowing. seed*2 + spread is plenty
      // for cheap raws and keeps per-unit escrow low (more units affordable).
      int limit = std::min(trade_config_.market_price_max,
                           std::max(2, seed * 2 + trade_config_.market_spread));
      int affordable = granite / std::max(1, limit);
      int qty = std::min({need, 20, affordable});
      if (qty <= 0)
        continue;
      IntentTrade t;
      t.resource_id = rid;
      t.quantity = qty;
      t.limit_price = limit;
      t.is_buy = true;
      return t;
    }
    return std::nullopt;
  }

  // Hauler: a mobile depot. Bulk-deliver to the factory when laden (or in
  // Converge), otherwise park near the active mining cluster so miners can
  // transfer into its 2,000 kg hold.
  Intent PickHaulerGoal(BotId id, const BotState &state, World &world,
                        Phase phase) {
    Nav nav = BfsTwoPass(state.position, world);
    int carried = TotalCargo(state);
    int cap = world.CargoCapacity(state.variant);
    bool laden = carried * 100 >= cap * params_.hauler_deliver_fraction;

    if (carried > 0 && (phase == Phase::Converge || laden))
      if (auto d = MakeDeliveringTo(id, state, world, nav, world.factory_id,
                                    world.factory_pos))
        return *d;

    // Reposition to the centroid of the resource still in demand.
    if (auto target = DemandCentroidTile(world, nav)) {
      if (!(state.position == *target)) {
        MovementPlan route = BuildMovementPlan(nav, *target, world);
        if (!route.empty()) {
          IntentRelocating r;
          r.dest = *target;
          r.route = std::move(route);
          return r;
        }
      }
    }
    // Nothing better to do (no demand mapped yet): hold position and absorb.
    return IntentIdle{};
  }

  // Scout: stand within its buff radius of the densest friendly miner cluster
  // (doubling their mine speed) and scan with its long range while there.
  Intent PickScoutGoal(BotId id, const BotState &state, World &world) {
    Nav nav = BfsTwoPass(state.position, world);
    auto cluster = MinerClusterCentroid(world);
    int buff = world.BuffRadiusOf(state.variant);
    if (cluster && buff > 0) {
      int dx = (int)state.position.x - cluster->x;
      int dy = (int)state.position.y - cluster->y;
      // Hysteresis leash: only re-chase the (constantly moving) cluster centroid
      // once we've drifted WELL outside buff range. Chasing the exact centroid
      // every tick made the scout ping-pong on the spot, because the centroid
      // jitters by a tile or two as miners move.
      int leash = buff + params_.scout_leash_slack;
      if (dx * dx + dy * dy > leash * leash) {
        if (auto target = NearestReachableTo(nav, world, *cluster)) {
          if (!(state.position == *target)) {
            MovementPlan route = BuildMovementPlan(nav, *target, world);
            if (!route.empty()) {
              IntentRelocating r;
              r.dest = *target;
              r.route = std::move(route);
              return r;
            }
          }
        }
      }
      // Within leash: hold the post and scan from HERE — never roam off the
      // cluster chasing a distant scan center (that was the other half of the
      // bounce). If nothing is in scan range, just sit and keep buffing.
      return MakeScouting(id, state, world, nav, /*allow_move=*/false);
    }
    // No cluster yet: free-roam scout to reveal the map.
    return MakeScouting(id, state, world, nav);
  }

#include "build_order.inc" // Build trigger — fields the specialised fleet
#include "craft_scheduler.inc" // Crafting scheduler — dependency order, demand-gated
#include "refinery.inc" // Refineries (extra factories)
  // ======================================================================
  //  Mobile factory (E4)
  // ======================================================================

  std::optional<json::Position> ShouldRelocateFactory(const World &world,
                                                      Phase phase,
                                                      const Nav &factory_nav) {
    if (phase == Phase::Converge || relocate_cd_ > 0)
      return std::nullopt;
    auto centroid = DemandCentroid(world);
    if (!centroid)
      return std::nullopt;
    double cur = std::hypot((double)world.factory_pos.x - centroid->x,
                            (double)world.factory_pos.y - centroid->y);
    // Inch toward the demand: best reachable tile within a step budget that is
    // meaningfully closer to the centroid than we are now.
    int budget = std::max(5, params_.relocate_min_gain * 2);
    std::optional<json::Position> best;
    double best_d = cur;
    for (const auto &[pos, steps] : factory_nav.dist) {
      if (steps == 0 || steps > budget || world.IsBlocked(pos))
        continue;
      double d = std::hypot((double)pos.x - centroid->x,
                            (double)pos.y - centroid->y);
      if (d < best_d) {
        best_d = d;
        best = pos;
      }
    }
    if (best && cur - best_d >= params_.relocate_min_gain)
      return best;
    return std::nullopt;
  }

#include "mine_select.inc" // Mining intent constructors (FindMineTarget/TryMine/TryDig)
#include "silicon_free.inc" // Silicon-free recipe predicate + refinery feed raws
#include "delivery.inc" // Delivery routing (MakeDelivering/MakeDeliveringTo)
#include "scout.inc" // Scouting intent constructor (MakeScouting)
  // ======================================================================
  //  Spatial helpers (centroids for haulers / scouts / relocation)
  // ======================================================================

  // Net-demand-weighted centroid of resource tiles still worth mining.
  std::optional<json::Position> DemandCentroid(const World &world) const {
    double sx = 0, sy = 0;
    long w = 0;
    for (const auto &[pos, chunks] : world.resource_tiles) {
      int weight = 0;
      for (const auto &c : chunks)
        if (c.amount > 0 && plan_.NetDemand(c.id) > 0)
          weight += std::min((int)c.amount, plan_.NetDemand(c.id));
      if (weight <= 0)
        continue;
      sx += (double)pos.x * weight;
      sy += (double)pos.y * weight;
      w += weight;
    }
    if (w == 0)
      return std::nullopt;
    return json::Position{(Kilometer)std::lround(sx / w),
                          (Kilometer)std::lround(sy / w)};
  }

  std::optional<json::Position> DemandCentroidTile(const World &world,
                                                   const Nav &nav) const {
    auto c = DemandCentroid(world);
    if (!c)
      return std::nullopt;
    return NearestReachableTo(nav, world, *c);
  }

  std::optional<json::Position> MinerClusterCentroid(const World &world) const {
    double sx = 0, sy = 0;
    int n = 0;
    for (const auto &[bid, st] : world.our_bots)
      if (st.variant == json::Variant::kMiningBot ||
          st.variant == json::Variant::kAdvancedMinerBot) {
        sx += st.position.x;
        sy += st.position.y;
        ++n;
      }
    if (n == 0)
      return std::nullopt;
    return json::Position{(Kilometer)std::lround(sx / n),
                          (Kilometer)std::lround(sy / n)};
  }

  // Reachable, traversable tile closest (Euclidean) to `target`.
  std::optional<json::Position> NearestReachableTo(const Nav &nav,
                                                   const World &world,
                                                   json::Position target) const {
    std::optional<json::Position> best;
    double best_d = std::numeric_limits<double>::infinity();
    for (const auto &[pos, steps] : nav.dist) {
      if (world.IsBlocked(pos))
        continue;
      double d = std::hypot((double)pos.x - target.x, (double)pos.y - target.y);
      if (d < best_d) {
        best_d = d;
        best = pos;
      }
    }
    return best;
  }

  // Anti-stall escape hatch (called only by the Tick watchdog, for a bot that has
  // made zero progress for kStallWindow updates AND has no goal). ALWAYS yields a
  // movement intent when any move at all is possible, so a bot can never sit
  // frozen: (1) walk toward the factory; (2) if no walking route exists, DIG out
  // toward the factory through the nearest wall; (3) else move to the farthest
  // reachable tile to change vantage and reveal new routes. Cheap one-off BFS —
  // rare path, so the extra BFS cost is negligible.
  Intent ForceUnstick(BotId id, const BotState &state, World &world) {
    Nav nav = Bfs(state.position, world);
    auto as_move = [](MovementPlan route) -> Intent {
      IntentRelocating r;
      r.dest = route.destination();
      r.route = std::move(route);
      return r;
    };
    if (world.factory_id != 0) {
      MovementPlan route = BuildMovementPlan(nav, world.factory_pos, world);
      if (route.empty())
        if (auto t = NearestReachableTo(nav, world, world.factory_pos))
          route = BuildMovementPlan(nav, *t, world);
      if (!route.empty()) {
        SPDLOG_INFO("commander: bot {} STALLED → escape toward factory", id);
        return as_move(std::move(route));
      }
      if (auto d = DigEscape(id, state, world, nav, world.factory_pos)) {
        SPDLOG_INFO("commander: bot {} STALLED → dig-escape", id);
        return *d;
      }
    }
    // No factory or no dig route home: head for the farthest reachable tile to
    // break the positional deadlock and reveal new map.
    std::optional<json::Position> far;
    int best = 0;
    for (const auto &[pos, steps] : nav.dist) {
      if (world.IsBlocked(pos) || pos == state.position)
        continue;
      if (steps > best) {
        best = steps;
        far = pos;
      }
    }
    if (far) {
      MovementPlan route = BuildMovementPlan(nav, *far, world);
      if (!route.empty()) {
        SPDLOG_INFO("commander: bot {} STALLED → escape to frontier ({},{})", id,
                    far->x, far->y);
        return as_move(std::move(route));
      }
    }
    return IntentIdle{};
  }

  // Goal-directed dig (escape variant of TryDig): dig the nearest wall on a
  // dig-path from the bot toward `goal`, to break out of an enclosure that has no
  // walking route. Not demand/resource gated — purely to free a wedged bot.
  std::optional<Intent> DigEscape(BotId id, const BotState &state, World &world,
                                  const Nav &nav, json::Position goal) {
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    Nav dignav = Bfs(state.position, world, /*allow_dig=*/true);
    json::Position dig_goal = goal;
    if (!dignav.reached(goal)) {
      std::optional<json::Position> best;
      double bd = std::numeric_limits<double>::infinity();
      for (const auto &[pos, steps] : dignav.dist) {
        double d = std::hypot((double)pos.x - goal.x, (double)pos.y - goal.y);
        if (d < bd) {
          bd = d;
          best = pos;
        }
      }
      if (!best)
        return std::nullopt;
      dig_goal = *best;
    }
    std::vector<json::Position> path = ReconstructPath(dignav, dig_goal);
    std::optional<json::Position> wall, approach;
    for (const auto &tile : path) {
      if (!world.IsBlocked(tile) || !world.IsDiggable(tile))
        continue;
      // Don't dig a tier-2 wall (e.g. Silicon) with a bot that can't mine tier-2:
      // the server rejects it (kInvalidActionForThisBotVariant) and the bot
      // re-stalls. Leave it; an advanced miner can clear it.
      auto bchk = world.blockers.find(tile);
      if (bchk != world.blockers.end() &&
          world.ResourceTier(bchk->second.id) >= 2 &&
          !world.CanMineTier2(state.variant))
        continue;
      for (int k = 0; k < 4; ++k) {
        json::Position n{(Kilometer)(tile.x + dx[k]), (Kilometer)(tile.y + dy[k])};
        if (!world.InBounds(n.x, n.y) || world.IsBlocked(n))
          continue;
        if (!(n == state.position || nav.reached(n)))
          continue;
        wall = tile;
        approach = n;
        break;
      }
      if (wall)
        break;
    }
    if (!wall)
      return std::nullopt;
    auto bit = world.blockers.find(*wall);
    if (bit == world.blockers.end())
      return std::nullopt;
    json::ResourceChunk blk = bit->second;
    if (!ReserveMine(*wall, id))
      return std::nullopt;
    int mine_dist = world.config().action_mine_max_distance;
    if (detail::WithinDist(state.position, *wall, mine_dist)) {
      IntentMining m;
      m.tile = *wall;
      m.resource_id = blk.id;
      m.dig = true;
      return Intent{m};
    }
    MovementPlan route = BuildMovementPlan(nav, *approach, world);
    if (route.empty()) {
      mine_reservations_.erase(*wall);
      return std::nullopt;
    }
    IntentMovingToMine m;
    m.tile = *wall;
    m.approach = *approach;
    m.resource_id = blk.id;
    m.route = std::move(route);
    return Intent{m};
  }

  // ======================================================================
#include "scan_score.inc" // Scan scoring (ScarceFrontier/BestScanCenter)
  // ======================================================================
  //  Reservations (released only by the prune pass)
  // ======================================================================

  bool MineReservedByOther(json::Position p, BotId id) const {
    auto it = mine_reservations_.find(p);
    return it != mine_reservations_.end() && it->second != id;
  }
  bool ScanReservedByOther(json::Position p, BotId id) const {
    auto it = scan_reservations_.find(p);
    return it != scan_reservations_.end() && it->second != id;
  }
  bool ReserveMine(json::Position p, BotId id) {
    auto it = mine_reservations_.find(p);
    if (it != mine_reservations_.end())
      return it->second == id;
    mine_reservations_[p] = id;
    return true;
  }
  bool ReserveScan(json::Position p, BotId id) {
    auto it = scan_reservations_.find(p);
    if (it != scan_reservations_.end())
      return it->second == id;
    scan_reservations_[p] = id;
    return true;
  }

  void PruneStaleMineReservations(const World &world) {
    for (auto it = mine_reservations_.begin(); it != mine_reservations_.end();) {
      bool tile_empty = !world.resource_tiles.count(it->first) &&
                        !world.blockers.count(it->first);
      auto t = MineTargetOf(intents_[it->second]);
      bool stale_owner = !t || !(*t == it->first);
      if (tile_empty || stale_owner)
        it = mine_reservations_.erase(it);
      else
        ++it;
    }
  }
  void PruneStaleScanReservations(const World &world) {
    for (auto it = scan_reservations_.begin(); it != scan_reservations_.end();) {
      bool covered = UnknownCount(it->first, world,
                                  world.config().action_scan_radius) == 0;
      auto c = ScanCenterOf(intents_[it->second]);
      bool stale_owner = !c || !(*c == it->first);
      if (covered || stale_owner)
        it = scan_reservations_.erase(it);
      else
        ++it;
    }
  }

  // ======================================================================
  //  Cancellation reconciliation
  // ======================================================================

  void ReconcileCancellations(World &world) {
    for (auto &[id, state] : world.our_bots) {
      JobId prev = bot_active_job_[id];
      if (state.job_id != 0) {
        bot_active_job_[id] = state.job_id;
        continue;
      }
      if (prev == 0)
        continue;
      bot_active_job_[id] = 0;
      auto jit = world.jobs.find(prev);
      if (jit == world.jobs.end())
        continue;
      const json::JobUpdate &job = jit->second;
      json::JobStatus s = job.status;
      if (!IsCancelled(s))
        continue;

      Intent &intent = intents_[id];

      if (s == json::JobStatus::kCancelledPathBlocked &&
          job.action == json::kMove && !(state.position == job.target_position)) {
        // Use the segment start (accurate) not state.position (stale after
        // mid-move): the bot may have moved several tiles before being blocked,
        // so Bresenham from the old cached position marks the wrong tile.
        // Segments are Bresenham-clear through KNOWN tiles at plan build time,
        // so the first UNKNOWN tile on the line is what turned out to be a wall.
        const MovementPlan *route = RouteOf(intent);
        if (route && !route->complete()) {
          json::Position seg_start = route->current_segment_start();
          for (const auto &p : BresenhamLine(seg_start, job.target_position)) {
            if (!world.InBounds(p.x, p.y))
              break;
            if (world.IsBlocked(p))
              break; // already in world model from land update this tick
            if (!world.IsKnown(p)) {
              world.MarkBlocked(p);
              SPDLOG_INFO("commander: bot {} path-blocked → wall ({},{})", id,
                          p.x, p.y);
              break;
            }
          }
        }
      }

      if (s == json::JobStatus::kCancelled && job.action == json::kMine) {
        detail::EraseResourceFromTile(world, job.target_position,
                                      job.target_chunk.id);
        SPDLOG_INFO("commander: bot {} mine cancelled → erase r={} @({},{})", id,
                    job.target_chunk.id, job.target_position.x,
                    job.target_position.y);
      }

      intent = IntentIdle{};
    }
  }

  static bool IsCancelled(json::JobStatus s) {
    return s == json::JobStatus::kCancelledInsufficientEnergy ||
           s == json::JobStatus::kCancelledPathBlocked ||
           s == json::JobStatus::kCancelledBotMovedTooFar ||
           s == json::JobStatus::kCancelled;
  }

  // ======================================================================
  //  Small helpers
  // ======================================================================

  // Returns a pointer to the MovementPlan inside any moving intent, or nullptr.
  static const MovementPlan *RouteOf(const Intent &intent) {
    return std::visit(
        [](const auto &s) -> const MovementPlan * {
          using T = std::decay_t<decltype(s)>;
          if constexpr (std::is_same_v<T, IntentMovingToMine>)
            return &s.route;
          else if constexpr (std::is_same_v<T, IntentScouting>)
            return &s.route;
          else if constexpr (std::is_same_v<T, IntentDelivering>)
            return &s.route;
          else if constexpr (std::is_same_v<T, IntentRelocating>)
            return &s.route;
          else
            return nullptr;
        },
        intent);
  }

  static std::optional<json::Position> MineTargetOf(const Intent &intent) {
    return std::visit(
        [](const auto &s) -> std::optional<json::Position> {
          using T = std::decay_t<decltype(s)>;
          if constexpr (std::is_same_v<T, IntentMovingToMine>)
            return s.tile;
          else if constexpr (std::is_same_v<T, IntentMining>)
            return s.tile;
          else
            return std::nullopt;
        },
        intent);
  }
  static std::optional<json::Position> ScanCenterOf(const Intent &intent) {
    return std::visit(
        [](const auto &s) -> std::optional<json::Position> {
          using T = std::decay_t<decltype(s)>;
          if constexpr (std::is_same_v<T, IntentScouting>)
            return s.center;
          else
            return std::nullopt;
        },
        intent);
  }

  int TotalCargo(const BotState &state) const {
    int total = 0;
    for (const auto &c : state.cargo)
      total += c.amount;
    return total;
  }

  // Resource matching `pred` on a tile that we still need (net demand > 0).
  // Pass ignore_demand=true to allow picking zero-demand resources (stockpile).
  std::optional<std::pair<ResourceId, int>>
  PickResourceOnTile(json::Position pos, const World &world,
                     const std::function<bool(ResourceId)> &pred,
                     bool ignore_demand = false) const {
    auto it = world.resource_tiles.find(pos);
    if (it == world.resource_tiles.end())
      return std::nullopt;
    for (const auto &c : it->second) {
      if (c.amount <= 0 || !world.tracked_resources.count(c.id))
        continue;
      if (!ignore_demand && plan_.NetDemand(c.id) <= 0)
        continue;
      if (!pred(c.id))
        continue;
      return std::make_pair(c.id, (int)c.amount);
    }
    return std::nullopt;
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

  // Known resource-bearing tiles within Chebyshev `reach` of a candidate scan
  // center — a proxy for local deposit density. Resources cluster, so unexplored
  // ground NEXT TO a dense cluster is the likeliest place to find MORE. Biasing
  // scans by this (combined with the unknown-tile term) targets cluster frontiers
  // instead of the average position of scattered tiles (which can be empty space
  // between separate clusters — the ScarceFrontier centroid flaw).
  int ResourceDensity(json::Position center, const World &world, int reach) const {
    int n = 0;
    for (const auto &[pos, chunks] : world.resource_tiles) {
      if (std::max(std::abs((int)pos.x - center.x),
                   std::abs((int)pos.y - center.y)) > reach)
        continue;
      for (const auto &c : chunks)
        if (c.amount > 0) {
          ++n;
          break;
        }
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
  //  State
  // ======================================================================

  json::MapConfig config_;
  json::TradeConfig trade_config_;
  StrategyParams params_;
  BuildTargets targets_;
  ProductionPlan plan_;
  std::vector<int> craft_order_; // recipe ids, producer-before-consumer
  std::unordered_map<BotId, Intent> intents_;
  std::unordered_map<json::Position, BotId> mine_reservations_;
  std::unordered_map<json::Position, BotId> scan_reservations_;
  std::unordered_map<BotId, JobId> bot_active_job_;
  std::unordered_map<BotId, uint64_t> busy_until_seq_; // kBotAlreadyHasJob backoff
  // Anti-stall watchdog: last position seen + last update at which each bot made
  // progress (moved / held a job / was actively recharging). Drives ForceUnstick.
  std::unordered_map<BotId, json::Position> last_pos_;
  std::unordered_map<BotId, uint64_t> progress_seq_;
  static constexpr uint64_t kStallWindow = 16; // no-progress updates → force-unstick
  bool chain_started_{false}; // factory has ever held a crafted good (Steel..Rocket)
  // update_seq past which a still-unstarted chain (no intermediate ever crafted)
  // is treated as hard-blocked → miners explore for the missing raw. Healthy ramps
  // craft Steel by ~tick 200-400 and trip chain_started_ well before this.
  static constexpr uint64_t kHardBlockSeq = 1200;
  Phase last_logged_phase_{Phase::Bootstrap};
  Phase phase_floor_{Phase::Bootstrap}; // monotonic: phase only advances
  int relocate_cd_{0};
  uint64_t starve_since_seq_{0}; // when a binding tier-1 raw first hit 0 (0=none)
  // Ramp miner scaling: extra basic miner authorised before the first adv miner
  // when the ramp is haul-starved; start_basic_miners_ = miner count at ramp start.
  uint64_t ramp_starve_seq_{0};
  int ramp_help_miners_{0};
  int start_basic_miners_{-1};

  friend struct CommanderPeer;
};

} // namespace miningbots::client

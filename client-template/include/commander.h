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

  explicit Commander(const json::MapConfig &config)
      : config_(config), params_(StrategyParams::Derive(config)) {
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
        world.factory_id != 0 ? Bfs(world.factory_pos, world) : Nav{};
    plan_ = BuildProductionPlan(world, targets_);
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
      if (state.job_id != 0)
        continue; // bot busy (server truth)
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

      if (std::holds_alternative<IntentIdle>(intent)) {
        intent = PickGoal(id, state, world, phase, factory_nav);
        if (!std::holds_alternative<IntentIdle>(intent)) {
          Step st2 = ExecuteIntent(intent, state, *actor, world);
          if (st2 == Step::Done)
            intent = IntentIdle{};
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

  // ======================================================================
  //  Mining priority (scarcity- & cost-weighted, over net demand)
  // ======================================================================

  // Raws this bot's variant is allowed to mine (tier-2 needs can_mine_tier2).
  bool CanMineResource(const World &world, json::Variant v, ResourceId id) const {
    return world.ResourceTier(id) <= 1 || world.CanMineTier2(v);
  }

  std::optional<ResourceId> PriorityResource(const World &world,
                                             const Nav &factory_nav) const {
    std::optional<ResourceId> best;
    double best_risk = -1.0;
    for (ResourceId id : world.tracked_resources) {
      int rem = plan_.NetDemand(id);
      if (rem <= 0)
        continue;
      int reach = KnownReachableMass(id, world, factory_nav);
      double rate_penalty =
          (double)world.MineEnergyOf(id) / std::max(1, world.MineAmountOf(id));
      double risk = ((double)rem / std::max(1, reach)) * rate_penalty;
      if (!best || risk > best_risk) {
        best_risk = risk;
        best = id;
      }
    }
    return best;
  }

  // Raws worth steering miners to: either we can't see enough in the ground for
  // the remaining demand, OR the factory's bin for it is running low. The bin
  // clause keeps EVERY needed input topped up, so crafting never stalls on one
  // depleted input — the rare Unobtanium (1 per Reactor Core) was sitting in 14
  // known tiles while miners kept refilling the already-overstocked Adamantite.
  std::unordered_set<ResourceId> ScarceResources(const World &world,
                                                 const Nav &factory_nav) const {
    std::unordered_set<ResourceId> out;
    for (ResourceId id : world.tracked_resources) {
      int rem = plan_.NetDemand(id);
      if (rem <= 0)
        continue;
      if (KnownReachableMass(id, world, factory_nav) < rem ||
          world.FactoryHolding(id) < params_.factory_raw_buffer)
        out.insert(id);
    }
    return out;
  }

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

  Intent PickMinerGoal(BotId id, const BotState &state, World &world,
                       Phase phase, const Nav &factory_nav) {
    Nav nav = Bfs(state.position, world); // one BFS per bot per tick (E3)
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
      return TryMine(id, state, world, nav, pred_any, /*ignore_demand=*/true);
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

    std::vector<std::function<Intent()>> ladder;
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
    else if (plan_.NetDemand(FinalGoodId()) > 0)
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
    int e_floor = world.config().max_bot_energy * params_.relocate_energy_frac / 100;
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

  // Hauler: a mobile depot. Bulk-deliver to the factory when laden (or in
  // Converge), otherwise park near the active mining cluster so miners can
  // transfer into its 2,000 kg hold.
  Intent PickHaulerGoal(BotId id, const BotState &state, World &world,
                        Phase phase) {
    Nav nav = Bfs(state.position, world);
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
    Nav nav = Bfs(state.position, world);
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

  // ======================================================================
  //  Build trigger — fields the specialised fleet (intermediate-gated)
  // ======================================================================

  std::optional<json::Variant> WantBuild(const World &world, Phase phase) const {
    if (phase == Phase::Converge)
      return std::nullopt;

    // Run-1 fallback: build plain mining bots, EV-gated, up to the area cap.
    if (!world.IsRun2()) {
      if (CountMiners(world) >= params_.max_miners_hard)
        return std::nullopt;
      if (!FactoryAffords(world, json::Variant::kMiningBot))
        return std::nullopt;
      return Run1BuildEv(world) ? std::optional(json::Variant::kMiningBot)
                                : std::nullopt;
    }

    // Build order (user-directed multi-factory): ONE advanced miner first to get
    // the scarce Silicon flowing, THEN the first extra FACTORY (a refinery that
    // parallelises Steel/Composite crafting — the single assembler is the
    // crafting bottleneck), THEN the rest of the advanced-miner fleet, then any
    // remaining factories, then basic miners. CountVariant(kFactoryBot) includes
    // the assembler, so target 2 = assembler + 1 refinery.
    struct Step {
      json::Variant v;
      int target;
      bool block; // a milestone we WAIT for (bank toward it) instead of skipping
    };
    // Single-assembler plan (extra factories dropped — see strategy_params). One
    // advanced miner first to get Silicon flowing, then the cheap plain-mining
    // fleet for raw throughput, then the full advanced-miner fleet (Silicon +
    // Unobtanium reach — the binding constraints). No factory builds: the 400-Vib
    // price collapsed the run. Extra factory steps are appended only if
    // target_extra_factories > 0 (currently 0).
    std::vector<Step> steps = {
        {json::Variant::kAdvancedMinerBot, 1, false},
        {json::Variant::kMiningBot, targets_.basic_miners, false},
        {json::Variant::kAdvancedMinerBot, targets_.advanced_miners, false},
    };
    if (params_.target_extra_factories > 0)
      steps.push_back(
          {json::Variant::kFactoryBot, 1 + params_.target_extra_factories, false});
    for (const Step &s : steps) {
      if (world.CountVariant(s.v) >= s.target)
        continue;
      if (config_.BuildCost(s.v).empty())
        continue; // server didn't publish a cost — unbuildable this match
      if (FactoryAffords(world, s.v))
        return s.v;
      // Not affordable yet. A `block` milestone (the first refinery) is one we
      // COMMIT to: stop here and let miners bank its cost (mainly 400 Vibranium)
      // rather than racing ahead to build cheaper bots that would spend the very
      // Vibranium we are trying to save (a MiningBot costs 50 Vib). Blocking is
      // safe even if the factory never becomes affordable — the assembler keeps
      // crafting the rocket chain while blocked, so the win still progresses.
      if (s.block)
        return std::nullopt;
    }
    return std::nullopt;
  }

  // We are actively saving up for the first extra factory (a refinery): the first
  // advanced miner exists (Silicon flowing), we hold fewer than 2 factories, the
  // refinery is not yet affordable but the raws to afford it DO exist. While true,
  // miners dump into the factory's cost resources (400 Vibranium + 50 Adamantite)
  // so the refinery actually gets built — its 400-Vibranium price never banks on
  // demand-driven mining alone.
  bool FactoryBuildPending(const World &world) const {
    if (params_.target_extra_factories <= 0)
      return false; // single-assembler plan — never fund/bank for a 2nd factory
    if (!world.IsRun2())
      return false;
    if (world.CountVariant(json::Variant::kFactoryBot) >= 2)
      return false; // already have the refinery
    if (world.CountVariant(json::Variant::kAdvancedMinerBot) < 1)
      return false; // first advanced miner comes before we fund the factory
    if (world.CountVariant(json::Variant::kMiningBot) < targets_.basic_miners)
      return false; // build the mining fleet first, THEN fund (banks faster)
    if (FactoryAffords(world, json::Variant::kFactoryBot))
      return false; // affordable now — WantBuild will build it this tick
    return true;    // committed: bank toward it (mirrors WantBuild's block)
  }

  // Soften funding: only a SMALL number of plain miners chase Vibranium for the
  // refinery at once — the rest keep mining the rocket chain. Over-funding (every
  // miner on Vibranium) once banked 360 Vib while starving the Steel chain to 0
  // rockets. Funders = the `kMaxFunders` lowest-id plain MiningBots (advanced
  // miners never fund: they are the only Silicon source). Deterministic so the
  // same bots fund every tick (no thrash).
  bool IsDesignatedFunder(BotId id, const World &world) const {
    if (!FactoryBuildPending(world))
      return false;
    constexpr int kMaxFunders = 2;
    std::vector<BotId> miners;
    for (const auto &[bid, st] : world.our_bots)
      if (st.variant == json::Variant::kMiningBot)
        miners.push_back(bid);
    std::sort(miners.begin(), miners.end());
    for (int i = 0; i < (int)miners.size() && i < kMaxFunders; ++i)
      if (miners[i] == id)
        return true;
    return false;
  }

  // The factory-cost raw a miner should fetch RIGHT NOW to fund the refinery, or
  // nullopt when every cost line is already banked (or no factory is pending).
  // Vibranium first (it is the dominant 400-unit line), then Adamantite.
  std::optional<ResourceId> FactoryFundResource(const World &world) const {
    if (!FactoryBuildPending(world))
      return std::nullopt;
    for (const auto &cost : config_.BuildCost(json::Variant::kFactoryBot)) {
      if (world.FactoryHolding(cost.id) + detail::InFlight(world, cost.id) <
          cost.amount)
        return cost.id;
    }
    return std::nullopt;
  }

  bool FactoryAffords(const World &world, json::Variant v) const {
    for (const auto &cost : config_.BuildCost(v))
      if (world.FactoryHolding(cost.id) < cost.amount)
        return false;
    return !config_.BuildCost(v).empty();
  }

  // Run-1 EV gate: a new miner must mine back its cost before the game ends.
  bool Run1BuildEv(const World &world) const {
    int build_cost_kg = 0;
    for (const auto &cost : config_.MiningBotBuildCost()) {
      if (world.Remaining(cost.id) <= cost.amount + params_.build_margin)
        return false;
      build_cost_kg += cost.amount;
    }
    double per_miner = PerMinerRate(world);
    int miners = std::max(1, CountMiners(world));
    int total_remaining = 0;
    for (const auto &[id, req] : world.quota_required)
      total_remaining += world.Remaining(id);
    double fleet_rate = std::max(0.001, miners * per_miner);
    double t_remaining = total_remaining / fleet_rate;
    double build_s = (double)config_.action_buildbot_interval / 1e6;
    double new_yield = per_miner * std::max(0.0, t_remaining - build_s);
    return new_yield > build_cost_kg;
  }

  double PerMinerRate(const World &world) const {
    double recharge_per_s =
        (double)config_.energy_recharge_per_interval /
        std::max(1.0, (double)config_.energy_recharge_interval / 1e6);
    double sum = 0;
    int n = 0;
    for (ResourceId id : world.tracked_resources) {
      if (plan_.NetDemand(id) <= 0)
        continue;
      sum += (double)world.MineEnergyOf(id) / std::max(1, world.MineAmountOf(id));
      ++n;
    }
    double energy_per_kg = n ? sum / n : 10.0;
    return (recharge_per_s / std::max(0.001, energy_per_kg)) * kBuildEfficiency;
  }

  int CountMiners(const World &world) const {
    return world.CountVariant(json::Variant::kMiningBot) +
           world.CountVariant(json::Variant::kAdvancedMinerBot);
  }

  // ======================================================================
  //  Crafting scheduler — dependency order, demand-gated
  // ======================================================================

  bool FactoryHasInputs(const World &world, const json::CraftRecipe &r) const {
    for (const auto &in : r.inputs)
      if (world.FactoryHolding(in.id) < in.amount)
        return false;
    return true;
  }

  Energy_t FactoryEnergy(const World &world) const {
    return world.our_bots.count(world.factory_id)
               ? world.our_bots.at(world.factory_id).energy
               : 0;
  }

  // kg of `id` to keep back for assembling ONE final good (Rocket Part), so a
  // lower craft (Composite, which eats 2 Steel) can't starve the final assembly.
  int FinalReserve(ResourceId id) const {
    int rid = RecipeIdFor(FinalGoodId());
    if (rid < 0)
      return 0;
    for (const auto &in : config_.craft_recipes[rid].inputs)
      if (in.id == id)
        return in.amount;
    return 0;
  }

  // Would crafting r still leave one final-good assembly's worth of each input?
  // The final good itself is exempt — it is allowed to consume the reserve.
  bool RespectsFinalReserve(const World &world, const json::CraftRecipe &r) const {
    if (IsFinalOutput(r.output_id))
      return true;
    for (const auto &in : r.inputs)
      if (world.FactoryHolding(in.id) - in.amount < FinalReserve(in.id))
        return false;
    return true;
  }

  // The recipe to craft NOW: the highest-tier in-demand product whose inputs are
  // already on hand and that we can pay for. Walking consumer-first pulls Steel
  // through into Composite/Rocket instead of stockpiling it. A recipe whose
  // inputs aren't ready is skipped (a lower tier will produce them); but if the
  // top ready recipe is only blocked on ENERGY we return nullopt rather than
  // burning energy on a cheaper craft — see ShouldBankEnergyForCraft.
  std::optional<int> PickCraftRecipe(const World &world) const {
    if (world.factory_id == 0)
      return std::nullopt;
    Energy_t energy = FactoryEnergy(world);
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (plan_.NetDemand(r.output_id) <= 0)
        continue; // already hold/inflight enough of this output
      if (!FactoryHasInputs(world, r))
        continue; // craft a lower tier first to produce these inputs
      if (!RespectsFinalReserve(world, r))
        continue; // don't cannibalise the Rocket Part's reserve (e.g. Steel)
      return energy >= r.craft_energy ? std::optional<int>(recipe_id)
                                      : std::nullopt; // else: bank energy
    }
    return std::nullopt;
  }

  // True when the next craft we want is ready except for energy — the factory
  // should idle and recharge rather than scout/relocate (which would burn the
  // energy we're trying to bank for it).
  bool ShouldBankEnergyForCraft(const World &world) const {
    if (world.factory_id == 0)
      return false;
    Energy_t energy = FactoryEnergy(world);
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (plan_.NetDemand(r.output_id) <= 0)
        continue;
      if (!FactoryHasInputs(world, r))
        continue;
      if (!RespectsFinalReserve(world, r))
        continue;
      return energy < r.craft_energy; // top ready recipe blocked only on energy
    }
    return false;
  }

  int RecipeIdFor(ResourceId out) const {
    for (int i = 0; i < (int)config_.craft_recipes.size(); ++i)
      if (config_.craft_recipes[i].output_id == out)
        return i;
    return -1;
  }

  // The variant we are currently saving up to build (first under-target in build
  // order with a published cost), ignoring affordability. While this is set we
  // are in "fleet-building" mode and craft toward ITS bill of materials.
  std::optional<json::Variant> PendingBuildTarget(const World &world) const {
    if (!world.IsRun2())
      return std::nullopt;
    const json::Variant order[] = {json::Variant::kScoutBot,
                                   json::Variant::kMiningBot,
                                   json::Variant::kAdvancedMinerBot};
    const int target[] = {targets_.scouts, targets_.basic_miners,
                          targets_.advanced_miners};
    for (int i = 0; i < 3; ++i) {
      if (world.CountVariant(order[i]) >= target[i])
        continue;
      if (config_.BuildCost(order[i]).empty())
        continue;
      return order[i];
    }
    return std::nullopt;
  }

  // Craft a step toward holding `out`: the deepest craftable prerequisite whose
  // own inputs are already on hand (e.g. to make Composite we may first need to
  // make Steel). Returns the recipe id, or nullopt (and sets `bank` if the step
  // is ready but energy-blocked, or leaves it for a raw we must mine).
  std::optional<int> CraftToProduce(const World &world, ResourceId out,
                                    Energy_t energy, bool &bank,
                                    int depth = 0) const {
    int rid = RecipeIdFor(out);
    if (rid < 0 || depth > 5)
      return std::nullopt; // a raw (mine it) or too deep
    const json::CraftRecipe &r = config_.craft_recipes[rid];
    for (const auto &in : r.inputs)
      if (world.FactoryHolding(in.id) < in.amount)
        if (auto sub = CraftToProduce(world, in.id, energy, bank, depth + 1))
          return sub; // a craftable input is short — make it first
    if (!FactoryHasInputs(world, r))
      return std::nullopt; // still missing a raw input → mining handles it
    if (energy < r.craft_energy) {
      bank = true;
      return std::nullopt;
    }
    return rid;
  }

  // Fleet-building mode: craft toward the pending build's bill of materials so we
  // top up every component it needs (e.g. the Steel an Advanced Miner needs on
  // top of Composite) instead of over-producing one intermediate for far-off
  // Rocket Parts and starving the build. nullopt once the fleet is complete.
  std::optional<int> CraftTowardBuild(const World &world, bool &bank) const {
    auto v = PendingBuildTarget(world);
    if (!v)
      return std::nullopt;
    Energy_t energy = FactoryEnergy(world);
    for (const auto &cost : config_.BuildCost(*v)) {
      if (world.FactoryHolding(cost.id) >= cost.amount)
        continue; // already hold enough of this component
      if (RecipeIdFor(cost.id) < 0)
        continue; // raw component — mining supplies it
      if (auto rid = CraftToProduce(world, cost.id, energy, bank))
        return rid;
    }
    return std::nullopt;
  }

  // ======================================================================
  //  Refineries (extra factories) — parallel intermediate crafting
  // ======================================================================

  static int HeldIn(const std::vector<json::ResourceChunk> &cargo,
                    ResourceId id) {
    int n = 0;
    for (const auto &c : cargo)
      if (c.id == id)
        n += c.amount;
    return n;
  }

  bool HasInputsIn(const std::vector<json::ResourceChunk> &cargo,
                   const json::CraftRecipe &r) const {
    for (const auto &in : r.inputs)
      if (HeldIn(cargo, in.id) < in.amount)
        return false;
    return true;
  }

  // A "final" output is a win-condition good (the Rocket Part). Every factory
  // crafts the full chain locally; only the FINISHED finals are consolidated to
  // the assembler (which holds the win) — that is all that needs moving.
  bool IsFinalOutput(ResourceId id) const {
    for (const auto &w : config_.win_condition)
      if (w.id == id)
        return true;
    return false;
  }

  // The win good (Rocket Part) id — what the assembler crafts toward.
  ResourceId FinalGoodId() const {
    return config_.win_condition.empty() ? 0 : config_.win_condition.front().id;
  }

  // Crafted intermediates held (craftable, non-final) — the Steel/Composite a
  // refinery makes and ships to the assembler.
  int IntermediateUnits(const std::vector<json::ResourceChunk> &cargo) const {
    int n = 0;
    for (const auto &c : cargo)
      if (c.amount > 0 && RecipeIdFor(c.id) >= 0 && !IsFinalOutput(c.id))
        n += c.amount;
    return n;
  }

  // A factory's next craft from its OWN cargo: highest-tier in-demand product
  // whose inputs are on hand and it can pay for. Each factory runs the full
  // chain locally (incl. Rocket Parts) so it stays self-sufficient.
  std::optional<int> PickCargoCraftRecipe(const World &world,
                                          const std::vector<json::ResourceChunk> &cargo,
                                          Energy_t energy) const {
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (plan_.NetDemand(r.output_id) <= 0)
        continue;
      if (!HasInputsIn(cargo, r))
        continue;
      return energy >= r.craft_energy ? std::optional<int>(recipe_id)
                                      : std::nullopt; // else bank energy
    }
    return std::nullopt;
  }

  bool CargoCraftShouldBank(const World &world,
                            const std::vector<json::ResourceChunk> &cargo,
                            Energy_t energy) const {
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (plan_.NetDemand(r.output_id) <= 0)
        continue;
      if (!HasInputsIn(cargo, r))
        continue;
      return energy < r.craft_energy;
    }
    return false;
  }

  // What a REFINERY should craft from its own cargo: the deepest-consumer
  // Silicon-free intermediate (Composite before Steel) whose inputs it holds.
  // Gated on the FINAL good still being owed — NOT on the intermediate's global
  // NetDemand. The global plan nets Steel/Composite against EVERY bot's cargo,
  // so once the assembler momentarily holds "enough" the refinery would idle on
  // a pile of raws (the hoard we saw: Vib=172, Adam starved, 3 Steel total). A
  // refinery's whole job is to keep converting raws→intermediates and shipping
  // them, so it crafts as long as Rocket Parts remain.
  std::optional<int> PickRefineryCraft(const World &world,
                                       const std::vector<json::ResourceChunk> &cargo,
                                       Energy_t energy) const {
    if (plan_.NetDemand(FinalGoodId()) <= 0)
      return std::nullopt; // win in hand — stop burning energy
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (!IsSiliconFreeCraft(world, r.output_id))
        continue; // Steel / Composite only — Silicon chain stays at the assembler
      if (!HasInputsIn(cargo, r))
        continue;
      return energy >= r.craft_energy ? std::optional<int>(recipe_id)
                                      : std::nullopt; // else bank energy
    }
    return std::nullopt;
  }

  bool RefineryCraftShouldBank(const World &world,
                               const std::vector<json::ResourceChunk> &cargo,
                               Energy_t energy) const {
    if (plan_.NetDemand(FinalGoodId()) <= 0)
      return false;
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (!IsSiliconFreeCraft(world, r.output_id))
        continue;
      if (!HasInputsIn(cargo, r))
        continue;
      return energy < r.craft_energy;
    }
    return false;
  }

  // A refinery factory (hybrid model): mass-craft the Silicon-FREE part of the
  // chain (Steel/Composite) from its own cargo — it has no Silicon, since the
  // advanced miners route that to the assembler — and ship a batch of those
  // intermediates (with any surplus raws) to the assembler, which concentrates
  // the scarce Silicon and assembles the Circuit/Reactor/Rocket finals. Idle
  // factories scan to reveal the map in the early game.
  Intent PickRefineryGoal(BotId id, const BotState &state, World &world) {
    Nav nav = Bfs(state.position, world);
    // 1. Ship a batch of intermediates (+ whatever else we hold) to the assembler.
    if (world.assembler_id != 0 &&
        IntermediateUnits(state.cargo) >= params_.refinery_ship_threshold)
      if (auto d = MakeDeliveringTo(id, state, world, nav, world.assembler_id,
                                    world.factory_pos))
        return *d; // ship all cargo — no only_resource_id filter
    // 2. Craft what we can from our own cargo (Steel/Composite without Silicon).
    if (auto rid = PickRefineryCraft(world, state.cargo, state.energy)) {
      SPDLOG_INFO("commander: refinery {} → Craft recipe {} ({})", id, *rid,
                  config_.craft_recipes[*rid].name);
      IntentCrafting c;
      c.recipe_id = *rid;
      return c;
    }
    // 3. Bank energy for the next craft rather than scan-burning it.
    if (RefineryCraftShouldBank(world, state.cargo, state.energy))
      return IntentIdle{};
    // 4. A refinery spawns ON the assembler's tile. Plain miners deliver to the
    //    NEAREST factory, and ties go to the assembler — so a co-located refinery
    //    never receives raws and starves idle (the bug we diagnosed). Make ONE
    //    decisive move out to the mining demand so miners feed it, then stay put
    //    (no thrashing — that wasted energy in the single-factory runs).
    if (auto dest = RefineryStation(id, state, world, nav)) {
      int e_floor =
          world.config().max_bot_energy * params_.relocate_energy_frac / 100;
      if ((int)state.energy >= e_floor) {
        MovementPlan route = BuildMovementPlan(nav, *dest, world);
        if (!route.empty()) {
          SPDLOG_INFO("commander: refinery {} → Stationing ({},{})", id, dest->x,
                      dest->y);
          IntentRelocating r;
          r.dest = *dest;
          r.route = std::move(route);
          return r;
        }
      }
      return IntentIdle{}; // need to recharge before the one move
    }
    // 5. Stationed and nothing to craft yet — hold position and recharge.
    return IntentIdle{};
  }

  // Where a refinery should sit: out among the mining demand so plain miners
  // (which deliver to the nearest factory) feed it raws. Returns a destination
  // ONLY while the refinery is still hugging the assembler (<=3 tiles); once it
  // has moved clear it returns nullopt so the refinery parks and crafts instead
  // of chasing a jittering centroid every tick.
  std::optional<json::Position> RefineryStation(BotId id, const BotState &state,
                                                World &world,
                                                const Nav &nav) const {
    if (world.assembler_id == 0)
      return std::nullopt;
    auto ait = world.our_bots.find(world.assembler_id);
    if (ait == world.our_bots.end())
      return std::nullopt;
    if (!detail::WithinDist(state.position, ait->second.position, 3))
      return std::nullopt; // already stationed clear of the assembler
    auto c = DemandCentroid(world);
    if (!c)
      c = MinerClusterCentroid(world);
    if (!c)
      return std::nullopt;
    return NearestReachableTo(nav, world, *c);
  }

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

  // ======================================================================
  //  Intent constructors
  // ======================================================================

  std::optional<MineTarget>
  FindMineTarget(BotId id, const World &world, const Nav &nav,
                 const std::function<bool(ResourceId)> &pred,
                 bool ignore_demand = false) const {
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    std::optional<MineTarget> best;
    int best_d = std::numeric_limits<int>::max();
    for (const auto &[pos, chunks] : world.resource_tiles) {
      if (MineReservedByOther(pos, id))
        continue;
      auto pick = PickResourceOnTile(pos, world, pred);
      if (!pick)
        continue;
      if (!ignore_demand && plan_.NetDemand(pick->first) <= 0)
        continue; // supply chain already covered — go deliver instead
      for (int k = 0; k < 4; ++k) {
        json::Position a{(Kilometer)(pos.x + dx[k]), (Kilometer)(pos.y + dy[k])};
        if (!world.InBounds(a.x, a.y) || !nav.reached(a))
          continue;
        int d = nav.steps_to(a);
        if (d < best_d) {
          best_d = d;
          best = MineTarget{pos, a, pick->first, pick->second};
        }
      }
    }
    return best;
  }

  Intent TryMine(BotId id, const BotState &state, World &world, const Nav &nav,
                 const std::function<bool(ResourceId)> &pred,
                 bool ignore_demand = false) {
    auto t = FindMineTarget(id, world, nav, pred, ignore_demand);
    if (!t)
      return IntentIdle{};
    if (!ReserveMine(t->tile, id))
      return IntentIdle{};

    int mine_dist = world.config().action_mine_max_distance;
    if (detail::WithinDist(state.position, t->tile, mine_dist)) {
      IntentMining m;
      m.tile = t->tile;
      m.resource_id = t->resource_id;
      // Stockpile mode (ignore_demand): mine a full load regardless of the
      // supply-chain cap, so idle miners keep feeding the factories.
      m.need_cap = ignore_demand ? world.CargoCapacity(state.variant)
                                 : plan_.NetDemand(t->resource_id);
      SPDLOG_INFO("commander: bot {} → Mining ({},{}) r={}", id, t->tile.x,
                  t->tile.y, t->resource_id);
      return m;
    }
    MovementPlan route = BuildMovementPlan(nav, t->approach, world);
    if (route.empty()) {
      mine_reservations_.erase(t->tile);
      return IntentIdle{};
    }
    IntentMovingToMine m;
    m.tile = t->tile;
    m.approach = t->approach;
    m.resource_id = t->resource_id;
    m.route = std::move(route);
    SPDLOG_INFO("commander: bot {} → MovingToMine tile({},{}) r={} {} segs", id,
                t->tile.x, t->tile.y, t->resource_id, m.route.segments.size());
    return m;
  }

  // Dig-through: mine the outermost wall on a dig-path to a needed-but-enclosed
  // resource. Reuses MovingToMine/Mining; repeated calls peel the enclosure.
  Intent TryDig(BotId id, const BotState &state, World &world, const Nav &nav,
                const std::function<bool(ResourceId)> &pred) {
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    Nav dignav = Bfs(state.position, world, /*allow_dig=*/true);

    std::optional<json::Position> target;
    int best = std::numeric_limits<int>::max();
    for (const auto &[pos, chunks] : world.resource_tiles) {
      auto pick = PickResourceOnTile(pos, world, pred);
      if (!pick || plan_.NetDemand(pick->first) <= 0)
        continue;
      bool normal = false;
      for (int k = 0; k < 4 && !normal; ++k) {
        json::Position n{(Kilometer)(pos.x + dx[k]), (Kilometer)(pos.y + dy[k])};
        if (world.InBounds(n.x, n.y) && !world.IsBlocked(n) &&
            (n == state.position || nav.reached(n)))
          normal = true;
      }
      if (normal)
        continue; // TryMine handles reachable tiles
      if (!dignav.reached(pos))
        continue;
      int d = dignav.steps_to(pos);
      if (d < best) {
        best = d;
        target = pos;
      }
    }
    if (!target)
      return IntentIdle{};

    std::vector<json::Position> path = ReconstructPath(dignav, *target);
    std::optional<json::Position> wall, approach;
    for (const auto &tile : path) {
      if (!world.IsBlocked(tile) || !world.IsDiggable(tile))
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
      return IntentIdle{};

    auto bit = world.blockers.find(*wall);
    if (bit == world.blockers.end())
      return IntentIdle{};
    json::ResourceChunk blk = bit->second;
    if (!ReserveMine(*wall, id))
      return IntentIdle{};

    int mine_dist = world.config().action_mine_max_distance;
    if (detail::WithinDist(state.position, *wall, mine_dist)) {
      IntentMining m;
      m.tile = *wall;
      m.resource_id = blk.id;
      m.dig = true; // mine the wall to clear it; amount computed by executor
      SPDLOG_INFO("commander: bot {} → Digging ({},{}) r={}", id, wall->x,
                  wall->y, blk.id);
      return m;
    }
    MovementPlan route = BuildMovementPlan(nav, *approach, world);
    if (route.empty()) {
      mine_reservations_.erase(*wall);
      return IntentIdle{};
    }
    IntentMovingToMine m;
    m.tile = *wall;
    m.approach = *approach;
    m.resource_id = blk.id;
    m.route = std::move(route);
    SPDLOG_INFO("commander: bot {} → DigMoveTo wall({},{}) {} segs", id, wall->x,
                wall->y, m.route.segments.size());
    return m;
  }

  // For a miner/hauler: deliver to the nearest depot — the factory, or a Hauler
  // that has spare capacity (mobile depots). Haulers themselves only home to
  // the factory.
  // Can a refinery craft `out` WITHOUT any Silicon (directly or transitively)?
  // True for Steel and Composite; false for Circuit/Reactor/Rocket. Silicon is
  // the only tier-2 raw, so an input with ResourceTier>=2 disqualifies a recipe.
  bool IsSiliconFreeCraft(const World &world, ResourceId out, int depth = 0) const {
    int rid = RecipeIdFor(out);
    if (rid < 0 || depth > 5)
      return false; // a raw is not a craft
    for (const auto &in : config_.craft_recipes[rid].inputs) {
      if (world.ResourceTier(in.id) >= 2)
        return false; // needs Silicon
      if (RecipeIdFor(in.id) >= 0 && !IsSiliconFreeCraft(world, in.id, depth + 1))
        return false;
    }
    return true;
  }

  // Raw resources a refinery should be fed: the raw inputs of every intermediate
  // it can craft without Silicon (Steel→Granite/Adamantite/Copper, Composite→
  // Vibranium). Silicon-dependent raws (Silicon itself, Unobtanium for Reactor)
  // are NOT here, so they keep flowing to the assembler that crafts those.
  std::unordered_set<ResourceId> RefineryFeedRaws(const World &world) const {
    std::unordered_set<ResourceId> s;
    for (const auto &r : config_.craft_recipes)
      if (IsSiliconFreeCraft(world, r.output_id))
        for (const auto &in : r.inputs)
          if (RecipeIdFor(in.id) < 0)
            s.insert(in.id);
    return s;
  }

  std::optional<IntentDelivering> MakeDelivering(BotId id, const BotState &state,
                                                 const World &world,
                                                 const Nav &nav) const {
    if (world.factory_id == 0)
      return std::nullopt;
    // Advanced miners carry the scarce Silicon — always home it to the ASSEMBLER
    // so the Silicon-dependent finals (Circuit/Reactor/Rocket) get concentrated
    // there.
    BotId dest_id = world.assembler_id ? world.assembler_id : world.factory_id;
    json::Position dest_pos = world.factory_pos;
    if (auto it = world.our_bots.find(dest_id); it != world.our_bots.end())
      dest_pos = it->second.position;
    if (state.variant != json::Variant::kAdvancedMinerBot) {
      // Deliver the WHOLE mixed load to the NEAREST factory. The refinery
      // stations out among the mining demand, so miners working near it feed it
      // the full raw mix — crucially the Adamantite its Steel needs, which the
      // old dominant-raw routing never steered to it (Granite dominated every
      // load, so the trace Adamantite rode along to wherever Granite went and the
      // refinery starved). Nearest-factory also splits the Steel/Composite
      // crafting load across both factories with the least travel — addressing
      // both the idle-refinery and the miners-move-too-much problems at once.
      if (world.factory_ids.size() > 1) {
        double best = std::hypot((double)state.position.x - dest_pos.x,
                                 (double)state.position.y - dest_pos.y);
        for (BotId fid : world.factory_ids) {
          auto it = world.our_bots.find(fid);
          if (it == world.our_bots.end())
            continue;
          double d = std::hypot((double)state.position.x - it->second.position.x,
                                (double)state.position.y - it->second.position.y);
          if (d < best) {
            best = d;
            dest_id = fid;
            dest_pos = it->second.position;
          }
        }
      }
      // A nearer hauler with spare room is an even better mobile depot.
      double dest_d = std::hypot((double)state.position.x - dest_pos.x,
                                 (double)state.position.y - dest_pos.y);
      for (const auto &[bid, st] : world.our_bots) {
        if (st.variant != json::Variant::kHaulerBot)
          continue;
        if (TotalCargo(st) >= world.CargoCapacity(st.variant))
          continue;
        double d = std::hypot((double)state.position.x - st.position.x,
                              (double)state.position.y - st.position.y);
        if (d < dest_d) {
          dest_d = d;
          dest_id = bid;
          dest_pos = st.position;
        }
      }
    }
    return MakeDeliveringTo(id, state, world, nav, dest_id, dest_pos);
  }

  std::optional<IntentDelivering>
  MakeDeliveringTo(BotId id, const BotState &state, const World &world,
                   const Nav &nav, BotId dest_id, json::Position dest_pos) const {
    if (dest_id == 0)
      return std::nullopt;
    IntentDelivering d;
    d.factory_id = dest_id;
    d.factory_pos = dest_pos;
    int xfer_dist = world.config().action_transfer_max_distance;
    if (detail::WithinDist(state.position, dest_pos, xfer_dist)) {
      d.sub = IntentDelivering::Sub::NeedToPick;
      SPDLOG_INFO("commander: bot {} → Delivering to {} (adjacent)", id, dest_id);
      return d;
    }
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    std::optional<json::Position> approach;
    int best_d = std::numeric_limits<int>::max();
    for (int k = 0; k < 4; ++k) {
      json::Position p{(Kilometer)(dest_pos.x + dx[k]),
                       (Kilometer)(dest_pos.y + dy[k])};
      if (!world.InBounds(p.x, p.y) || !nav.reached(p))
        continue;
      int dd = nav.steps_to(p);
      if (dd < best_d) {
        best_d = dd;
        approach = p;
      }
    }
    if (!approach)
      return std::nullopt;
    d.route = BuildMovementPlan(nav, *approach, world);
    if (d.route.empty())
      return std::nullopt;
    d.sub = IntentDelivering::Sub::Moving;
    SPDLOG_INFO("commander: bot {} → Delivering to {} via ({},{}) {} segs", id,
                dest_id, approach->x, approach->y, d.route.segments.size());
    return d;
  }

  Intent MakeScouting(BotId id, const BotState &state, const World &world,
                      const Nav &nav, bool allow_move = true) {
    auto center_opt = BestScanCenter(id, state, world);
    if (!center_opt)
      return IntentIdle{};
    json::Position center = *center_opt;
    if (!ReserveScan(center, id))
      return IntentIdle{};

    IntentScouting s;
    s.center = center;
    if (world.InScanRange(state.position, center, state.variant)) {
      s.sub = IntentScouting::Sub::Scanning;
      return s;
    }
    if (!allow_move) {
      // Caller wants a scan-in-place only (e.g. a scout holding its buff post);
      // the best center is out of range, so don't roam — release and idle.
      scan_reservations_.erase(center);
      return IntentIdle{};
    }
    std::optional<json::Position> stop;
    int best_dist = std::numeric_limits<int>::max();
    for (const auto &[pos, dist] : nav.dist) {
      if (!world.InScanRange(pos, center, state.variant))
        continue;
      if (dist < best_dist) {
        best_dist = dist;
        stop = pos;
      }
    }
    if (!stop) {
      scan_reservations_.erase(center);
      return IntentIdle{};
    }
    s.route = BuildMovementPlan(nav, *stop, world);
    if (s.route.empty()) {
      scan_reservations_.erase(center);
      return IntentIdle{};
    }
    s.sub = IntentScouting::Sub::Moving;
    return s;
  }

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

  // ======================================================================
  //  Scan scoring
  // ======================================================================

  std::optional<json::Position> ScarceFrontier(const World &world) const {
    std::optional<ResourceId> scarcest;
    Rarity_t best_rarity = 2.0f;
    for (ResourceId id : world.tracked_resources) {
      if (plan_.NetDemand(id) <= 0)
        continue;
      Rarity_t r = world.Rarity(id);
      if (!scarcest || r < best_rarity) {
        best_rarity = r;
        scarcest = id;
      }
    }
    if (!scarcest)
      return std::nullopt;
    long sx = 0, sy = 0, n = 0;
    for (const auto &[pos, chunks] : world.resource_tiles)
      for (const auto &c : chunks)
        if (c.id == *scarcest && c.amount > 0) {
          sx += pos.x;
          sy += pos.y;
          ++n;
          break;
        }
    if (n == 0)
      return std::nullopt;
    return json::Position{(Kilometer)(sx / n), (Kilometer)(sy / n)};
  }

  std::optional<json::Position> BestScanCenter(BotId id, const BotState &state,
                                               const World &world) const {
    int r = world.ScanRadiusOf(state.variant);
    std::vector<int> xs = AxisCenters(world.max_x(), r);
    std::vector<int> ys = AxisCenters(world.max_y(), r);
    auto frontier = ScarceFrontier(world);
    int diag = std::max(1, (int)world.max_x() + (int)world.max_y());

    std::optional<json::Position> best;
    double best_score = -std::numeric_limits<double>::infinity();
    for (int cx : xs)
      for (int cy : ys) {
        json::Position c{(Kilometer)cx, (Kilometer)cy};
        if (world.ScanUnreachable(c))
          continue; // server rejected this center before — never re-pick it
        int unknown = UnknownCount(c, world, r);
        if (unknown == 0)
          continue;
        double dist = std::hypot((double)cx - state.position.x,
                                 (double)cy - state.position.y);
        double score = unknown - params_.scan_alpha * dist;
        if (MineReservedByOther(c, id) || ScanReservedByOther(c, id))
          score -= params_.scan_beta;
        if (frontier) {
          double fd = std::hypot((double)cx - frontier->x,
                                 (double)cy - frontier->y);
          score += params_.scan_gamma * (1.0 - fd / diag);
        }
        if (score > best_score) {
          best_score = score;
          best = c;
        }
      }
    return best;
  }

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
        auto line = BresenhamLine(state.position, job.target_position);
        if (!line.empty()) {
          json::Position wall = line.front();
          if (world.InBounds(wall.x, wall.y) && !world.IsBlocked(wall)) {
            world.MarkBlocked(wall);
            SPDLOG_INFO("commander: bot {} path-blocked → wall ({},{})", id,
                        wall.x, wall.y);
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
  std::optional<std::pair<ResourceId, int>>
  PickResourceOnTile(json::Position pos, const World &world,
                     const std::function<bool(ResourceId)> &pred) const {
    auto it = world.resource_tiles.find(pos);
    if (it == world.resource_tiles.end())
      return std::nullopt;
    for (const auto &c : it->second) {
      if (c.amount <= 0 || !world.tracked_resources.count(c.id))
        continue;
      if (plan_.NetDemand(c.id) <= 0)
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
  StrategyParams params_;
  BuildTargets targets_;
  ProductionPlan plan_;
  std::vector<int> craft_order_; // recipe ids, producer-before-consumer
  std::unordered_map<BotId, Intent> intents_;
  std::unordered_map<json::Position, BotId> mine_reservations_;
  std::unordered_map<json::Position, BotId> scan_reservations_;
  std::unordered_map<BotId, JobId> bot_active_job_;
  std::unordered_map<BotId, uint64_t> busy_until_seq_; // kBotAlreadyHasJob backoff
  Phase last_logged_phase_{Phase::Bootstrap};
  Phase phase_floor_{Phase::Bootstrap}; // monotonic: phase only advances
  int relocate_cd_{0};

  friend struct CommanderPeer;
};

} // namespace miningbots::client

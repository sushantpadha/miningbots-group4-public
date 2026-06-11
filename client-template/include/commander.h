#pragma once

// Commander (DESIGN v3 §4–§7): assigns intents to idle bots, drives the
// per-tick execution loop, and owns ALL top-level transitions (A1). Holds the
// reservation tables (mine tiles, scan centers) and computes the game mode
// (Survey / Snowball / Harvest) and the completion-risk priority that bias
// goal selection. The factory is static this competition (S2); its goal-picker
// is the seam where a mobility policy would later plug in (E4).
//
// Per-bot control state = `intents_` + `bot_active_job_`. Actor pointers are
// rebuilt each tick from the `bots` vector (which may reallocate as new bots
// are built), so we never cache a dangling Bot*.

#include "base_client/bot.h"
#include "base_types.h"
#include "bot_intent.h"
#include "json/job_status.h"
#include "json/variant.h"
#include "pathing.h"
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

// Test peer: grants the unit tests access to the private decision methods
// (DeriveMode, PriorityResource, EnergyBoundedWant, scan scoring, …) without
// loosening encapsulation for production callers.
struct CommanderPeer;

class Commander {
public:
  enum class Mode { Survey, Snowball, Harvest };

  explicit Commander(const json::MapConfig &config)
      : config_(config), params_(StrategyParams::Derive(config)) {}

  void Tick(World &world, std::vector<Bot> &bots) {
    // Rebuild id → actor map (the bots vector may have reallocated).
    std::unordered_map<BotId, Bot *> actors;
    for (auto &b : bots)
      actors[b.bot_id_] = &b;

    ReconcileCancellations(world);
    PruneStaleMineReservations(world);
    PruneStaleScanReservations(world);

    Nav factory_nav = world.factory_id != 0
                          ? Bfs(world.factory_pos, world)
                          : Nav{};
    Mode mode = DeriveMode(world, factory_nav);
    if (mode != last_logged_mode_) {
      SPDLOG_INFO("commander: mode = {}", ModeName(mode));
      last_logged_mode_ = mode;
    }

    for (auto &[id, state] : world.our_bots) {
      if (state.job_id != 0)
        continue; // bot busy (server truth)
      auto ait = actors.find(id);
      if (ait == actors.end())
        continue;
      Bot *actor = ait->second;
      Intent &intent = intents_[id];

      Step step = ExecuteIntent(intent, state, *actor, world);
      if (step == Step::Done)
        intent = IntentIdle{};

      if (std::holds_alternative<IntentIdle>(intent)) {
        intent = PickGoal(id, state, world, mode, factory_nav);
        if (!std::holds_alternative<IntentIdle>(intent)) {
          Step st2 = ExecuteIntent(intent, state, *actor, world);
          if (st2 == Step::Done)
            intent = IntentIdle{};
        } else {
          SPDLOG_DEBUG("commander: bot {} idle (no useful goal)", id);
        }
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
  //  Mode & reachability
  // ======================================================================

  // Known mass of `id` on tiles that have a factory-reachable adjacent
  // approach tile — i.e. mass we could actually haul home.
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

  Mode DeriveMode(const World &world, const Nav &factory_nav) const {
    int total_remaining = 0;
    bool all_known_enough = true;
    bool any_zero_reachable = false;
    for (const auto &[id, req] : world.quota_required) {
      int rem = world.Remaining(id);
      if (rem <= 0)
        continue;
      total_remaining += rem;
      int reach = KnownReachableMass(id, world, factory_nav);
      if (reach == 0)
        any_zero_reachable = true;
      if (reach < (int)(rem * params_.safety_factor))
        all_known_enough = false;
    }
    if (total_remaining == 0)
      return Mode::Harvest;
    if (all_known_enough)
      return Mode::Harvest;
    if (total_remaining <= params_.harvest_threshold)
      return Mode::Harvest;
    if (CountUsefulScanCenters(world) == 0)
      return Mode::Harvest;
    if (any_zero_reachable)
      return Mode::Survey;
    return Mode::Snowball;
  }

  static const char *ModeName(Mode m) {
    switch (m) {
    case Mode::Survey:
      return "Survey";
    case Mode::Snowball:
      return "Snowball";
    case Mode::Harvest:
      return "Harvest";
    }
    return "?";
  }

  // ======================================================================
  //  Priority (completion-risk, scarcity-weighted) — §6
  // ======================================================================

  // Rarest-to-complete: how far our reachable supply falls short of the
  // remaining quota, weighted by per-kg mining cost (slow resources cost more
  // time). Higher = more urgent.
  std::optional<ResourceId> PriorityResource(const World &world,
                                             const Nav &factory_nav) const {
    std::optional<ResourceId> best;
    double best_risk = -1.0;
    for (const auto &[id, req] : world.quota_required) {
      int rem = world.Remaining(id);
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

  // Resources we cannot yet see enough of to finish (capture-first targets).
  std::unordered_set<ResourceId> ScarceResources(const World &world,
                                                 const Nav &factory_nav) const {
    std::unordered_set<ResourceId> out;
    for (const auto &[id, req] : world.quota_required) {
      int rem = world.Remaining(id);
      if (rem <= 0)
        continue;
      if (KnownReachableMass(id, world, factory_nav) < rem)
        out.insert(id);
    }
    return out;
  }

  // ======================================================================
  //  Goal selection — §6
  // ======================================================================

  Intent PickGoal(BotId id, const BotState &state, World &world, Mode mode,
                  const Nav &factory_nav) {
    if (state.variant == json::Variant::kFactoryBot)
      return PickFactoryGoal(id, state, world, mode, factory_nav);
    return PickMinerGoal(id, state, world, mode, factory_nav);
  }

  Intent PickMinerGoal(BotId id, const BotState &state, World &world, Mode mode,
                       const Nav &factory_nav) {
    Nav nav = Bfs(state.position, world); // one BFS per bot per tick (E3)
    int carried = TotalNeededCargo(state, world);
    int trip = world.config().action_transfer_amount_per_interval;

    auto priority = PriorityResource(world, factory_nav);
    auto scarce = ScarceResources(world, factory_nav);

    auto mine_pred_scarce = [&](ResourceId r) { return scarce.count(r) > 0; };
    auto mine_pred_priority = [&](ResourceId r) {
      return priority && r == *priority;
    };
    auto mine_pred_any = [&](ResourceId) { return true; };

    auto try_mine = [&](const std::function<bool(ResourceId)> &pred) -> Intent {
      return TryMine(id, state, world, nav, pred);
    };
    auto scout = [&]() -> Intent { return MakeScouting(id, state, world, nav); };
    auto dig = [&](const std::function<bool(ResourceId)> &pred) -> Intent {
      return TryDig(id, state, world, nav, pred);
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
    if (mode == Mode::Survey) {
      ladder = {[&] { return try_mine(mine_pred_scarce); },
                [&] { return try_mine(mine_pred_priority); },
                [&] { return scout(); },
                [&] { return try_mine(mine_pred_any); },
                [&] { return deliver_if(1); },
                [&] { return dig(mine_pred_scarce); },
                [&] { return dig(mine_pred_any); }};
    } else if (mode == Mode::Snowball) {
      ladder = {[&] { return deliver_if(trip); },
                [&] { return try_mine(mine_pred_scarce); },
                [&] { return try_mine(mine_pred_priority); },
                [&] { return try_mine(mine_pred_any); },
                [&] { return scout(); },
                [&] { return deliver_if(1); },
                [&] { return dig(mine_pred_scarce); },
                [&] { return dig(mine_pred_any); }};
    } else { // Harvest
      ladder = {[&] { return deliver_if(trip); },
                [&] { return try_mine(mine_pred_scarce); },
                [&] { return try_mine(mine_pred_priority); },
                [&] { return try_mine(mine_pred_any); },
                [&] { return deliver_if(1); },
                [&] { return dig(mine_pred_scarce); },
                [&] { return dig(mine_pred_any); },
                // Don't idle while the quota is unmet: scouting reveals ore
                // still hidden inside enclosures AND turns walls we only
                // bumped into (unknown contents) into diggable ones. Without
                // this, a late-game Harvest bot stalls in front of an enclosed
                // ore it can neither reach nor dig.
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
                         Mode mode, const Nav &factory_nav) {
    if (BuildTriggerFires(world, mode, factory_nav)) {
      SPDLOG_INFO("commander: bot {} → BuildingBot", id);
      return IntentBuildingBot{};
    }
    if (mode != Mode::Harvest) {
      Nav nav = Bfs(state.position, world);
      Intent sc = MakeScouting(id, state, world, nav);
      if (!std::holds_alternative<IntentIdle>(sc))
        return sc;
    }
    return IntentIdle{};
  }

  // ======================================================================
  //  Build trigger — aggressive, EV-gated (S1)
  // ======================================================================

  bool BuildTriggerFires(const World &world, Mode mode,
                         const Nav &factory_nav) const {
    if (mode == Mode::Harvest)
      return false;
    if (CountOurMiners(world) >= params_.max_miners_hard)
      return false;
    int build_cost_kg = 0;
    for (const auto &cost : config_.MiningBotBuildCost()) {
      if (world.FactoryHolding(cost.id) < cost.amount)
        return false;
      // Keep a margin so we don't spend the last of a quota resource.
      if (world.Remaining(cost.id) <= cost.amount + params_.build_margin)
        return false;
      build_cost_kg += cost.amount;
    }
    // EV: a new miner must mine back its cost before the game ends.
    double per_miner = PerMinerRate(world);
    int miners = std::max(1, CountOurMiners(world));
    int total_remaining = 0;
    for (const auto &[id, req] : world.quota_required)
      total_remaining += world.Remaining(id);
    double fleet_rate = std::max(0.001, miners * per_miner);
    double t_remaining = total_remaining / fleet_rate;
    double build_s = (double)config_.action_buildbot_interval / 1e6;
    double new_yield = per_miner * std::max(0.0, t_remaining - build_s);
    (void)factory_nav;
    return new_yield > build_cost_kg;
  }

  // Theoretical energy-limited harvest rate per miner (kg/s), discounted.
  double PerMinerRate(const World &world) const {
    double recharge_per_s =
        (double)config_.energy_recharge_per_interval /
        std::max(1.0, (double)config_.energy_recharge_interval / 1e6);
    double sum = 0;
    int n = 0;
    for (const auto &[id, req] : world.quota_required) {
      if (world.Remaining(id) <= 0)
        continue;
      sum += (double)world.MineEnergyOf(id) /
             std::max(1, world.MineAmountOf(id));
      ++n;
    }
    double energy_per_kg = n ? sum / n : 10.0;
    return (recharge_per_s / std::max(0.001, energy_per_kg)) * kBuildEfficiency;
  }

  int CountOurMiners(const World &world) const {
    int n = 0;
    for (const auto &[id, st] : world.our_bots)
      if (st.variant == json::Variant::kMiningBot)
        ++n;
    return n;
  }

  // ======================================================================
  //  Intent constructors
  // ======================================================================

  // Nearest reachable tile with a resource matching `pred` that mining would
  // actually advance the quota for: the factory still needs it AND the bot
  // isn't already carrying enough to cover that need. The cargo check is
  // essential — without it a bot that has mined the last few kg keeps
  // committing to (futile, want=0) Mining instead of delivering the winning
  // cargo, so the factory never crosses the quota and nobody wins.
  //
  // Affordability is intentionally NOT checked — a bot commits and the executor
  // recharges in place (commit-and-wait); skipping "currently unaffordable"
  // resources would starve expensive ones like Adamantite.
  std::optional<MineTarget>
  FindMineTarget(BotId id, const BotState &state, const World &world,
                 const Nav &nav,
                 const std::function<bool(ResourceId)> &pred) const {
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
      if (world.Remaining(pick->first) - CarriedOf(state, pick->first) <= 0)
        continue; // already carrying enough to finish it — go deliver instead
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

  // Commit to the nearest matching target. The mine amount (and the recharge
  // wait, if energy is short) is handled by ExecuteMining — the commander only
  // decides WHAT to mine, not WHEN it can afford it.
  Intent TryMine(BotId id, const BotState &state, World &world, const Nav &nav,
                 const std::function<bool(ResourceId)> &pred) {
    auto t = FindMineTarget(id, state, world, nav, pred);
    if (!t)
      return IntentIdle{};
    if (!ReserveMine(t->tile, id))
      return IntentIdle{};

    int mine_dist = world.config().action_mine_max_distance;
    if (detail::WithinDist(state.position, t->tile, mine_dist)) {
      IntentMining m;
      m.tile = t->tile;
      m.resource_id = t->resource_id;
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
    SPDLOG_INFO("commander: bot {} → MovingToMine tile({},{}) appr({},{}) r={} "
                "{} segs",
                id, t->tile.x, t->tile.y, t->approach.x, t->approach.y,
                t->resource_id, m.route.segments.size());
    return m;
  }

  // Dig-through (§6.1): when a needed resource matching `pred` is enclosed by
  // mineable walls (no normally-reachable approach) but is dig-reachable, mine
  // the outermost wall tile on the dig-path that we can stand orthogonally
  // beside. Reuses MovingToMine/Mining; repeated calls peel the enclosure.
  Intent TryDig(BotId id, const BotState &state, World &world, const Nav &nav,
                const std::function<bool(ResourceId)> &pred) {
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    Nav dignav = Bfs(state.position, world, /*allow_dig=*/true);

    // Nearest dig-reachable needed tile with no normal orthogonal approach.
    std::optional<json::Position> target;
    int best = std::numeric_limits<int>::max();
    for (const auto &[pos, chunks] : world.resource_tiles) {
      if (!PickResourceOnTile(pos, world, pred))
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

    // First wall on the dig-path that we can stand orthogonally beside.
    std::vector<json::Position> path = ReconstructPath(dignav, *target);
    std::optional<json::Position> wall, approach;
    for (const auto &tile : path) {
      if (!world.IsBlocked(tile) || !world.IsDiggable(tile))
        continue;
      for (int k = 0; k < 4; ++k) {
        json::Position n{(Kilometer)(tile.x + dx[k]),
                         (Kilometer)(tile.y + dy[k])};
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
      m.dig = true; // mine the wall to clear it; ExecuteMining computes amount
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
    SPDLOG_INFO("commander: bot {} → DigMoveTo wall({},{}) via ({},{}) {} segs",
                id, wall->x, wall->y, approach->x, approach->y,
                m.route.segments.size());
    return m;
  }

  std::optional<IntentDelivering>
  MakeDelivering(BotId id, const BotState &state, const World &world,
                 const Nav &nav) const {
    if (world.factory_id == 0)
      return std::nullopt;
    IntentDelivering d;
    d.factory_id = world.factory_id;
    d.factory_pos = world.factory_pos;
    int xfer_dist = world.config().action_transfer_max_distance;
    if (detail::WithinDist(state.position, world.factory_pos, xfer_dist)) {
      d.sub = IntentDelivering::Sub::NeedToPick;
      SPDLOG_INFO("commander: bot {} → Delivering (adjacent)", id);
      return d;
    }
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    std::optional<json::Position> approach;
    int best_d = std::numeric_limits<int>::max();
    for (int k = 0; k < 4; ++k) {
      json::Position p{(Kilometer)(world.factory_pos.x + dx[k]),
                       (Kilometer)(world.factory_pos.y + dy[k])};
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
    SPDLOG_INFO("commander: bot {} → Delivering via ({},{}) {} segs", id,
                approach->x, approach->y, d.route.segments.size());
    return d;
  }

  // Scouting with the §7 scan-score (unknown reveal − dist − reserved + scarce
  // direction). Routes to the closest reachable tile within scan range.
  Intent MakeScouting(BotId id, const BotState &state, const World &world,
                      const Nav &nav) {
    auto center_opt = BestScanCenter(id, state, world);
    if (!center_opt)
      return IntentIdle{};
    json::Position center = *center_opt;
    if (!ReserveScan(center, id))
      return IntentIdle{};

    IntentScouting s;
    s.center = center;
    if (world.InScanRange(state.position, center)) {
      s.sub = IntentScouting::Sub::Scanning;
      SPDLOG_INFO("commander: bot {} → Scouting ({},{}) in range", id, center.x,
                  center.y);
      return s;
    }
    std::optional<json::Position> stop;
    int best_dist = std::numeric_limits<int>::max();
    for (const auto &[pos, dist] : nav.dist) {
      if (!world.InScanRange(pos, center))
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
    SPDLOG_INFO("commander: bot {} → Scouting ({},{}) via ({},{}) {} segs", id,
                center.x, center.y, stop->x, stop->y, s.route.segments.size());
    return s;
  }

  // ======================================================================
  //  Scan scoring — §7
  // ======================================================================

  std::optional<json::Position> ScarceFrontier(const World &world) const {
    // Centroid of known tiles of the scarcest still-incomplete resource.
    std::optional<ResourceId> scarcest;
    Rarity_t best_rarity = 2.0f;
    for (const auto &[id, req] : world.quota_required) {
      if (world.Remaining(id) <= 0)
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
    int r = config_.action_scan_radius;
    std::vector<int> xs = AxisCenters(world.max_x(), r);
    std::vector<int> ys = AxisCenters(world.max_y(), r);
    auto frontier = ScarceFrontier(world);
    int diag = std::max(1, (int)world.max_x() + (int)world.max_y());

    std::optional<json::Position> best;
    double best_score = -std::numeric_limits<double>::infinity();
    for (int cx : xs)
      for (int cy : ys) {
        json::Position c{(Kilometer)cx, (Kilometer)cy};
        int unknown = UnknownCount(c, world);
        if (unknown == 0)
          continue; // not useful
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
  //  Reservations (released only by the prune pass — A4)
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
    for (auto it = mine_reservations_.begin();
         it != mine_reservations_.end();) {
      // A reservation can hold either a needed-resource tile or a dig target
      // (a blocker we're clearing); free it only when neither remains.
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
    for (auto it = scan_reservations_.begin();
         it != scan_reservations_.end();) {
      bool covered = UnknownCount(it->first, world) == 0;
      auto c = ScanCenterOf(intents_[it->second]);
      bool stale_owner = !c || !(*c == it->first);
      if (covered || stale_owner)
        it = scan_reservations_.erase(it);
      else
        ++it;
    }
  }

  // ======================================================================
  //  Cancellation reconciliation — T4–T7
  // ======================================================================

  void ReconcileCancellations(World &world) {
    for (auto &[id, state] : world.our_bots) {
      JobId prev = bot_active_job_[id];
      if (state.job_id != 0) {
        bot_active_job_[id] = state.job_id; // T7: real job running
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
        continue; // completed cleanly — nothing to undo

      Intent &intent = intents_[id];

      // T4: path-blocked move → the wall is the first step toward the target.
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

      // T6 (A5): a generic cancel on a Mine is authoritative — the resource is
      // gone from that tile. Erase it; no retry-counter.
      if (s == json::JobStatus::kCancelled && job.action == json::kMine) {
        detail::EraseResourceFromTile(world, job.target_position,
                                      job.target_chunk.id);
        SPDLOG_INFO("commander: bot {} mine cancelled → erase r={} @({},{})", id,
                    job.target_chunk.id, job.target_position.x,
                    job.target_position.y);
      }

      intent = IntentIdle{}; // prune releases any reservation next tick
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

  int TotalNeededCargo(const BotState &state, const World &world) const {
    int total = 0;
    for (const auto &c : state.cargo)
      if (c.amount > 0 && world.quota_required.count(c.id) &&
          world.Remaining(c.id) > 0)
        total += c.amount;
    return total;
  }

  int CarriedOf(const BotState &state, ResourceId id) const {
    int n = 0;
    for (const auto &c : state.cargo)
      if (c.id == id)
        n += c.amount;
    return n;
  }

  std::optional<std::pair<ResourceId, int>>
  PickResourceOnTile(json::Position pos, const World &world,
                     const std::function<bool(ResourceId)> &pred) const {
    auto it = world.resource_tiles.find(pos);
    if (it == world.resource_tiles.end())
      return std::nullopt;
    for (const auto &c : it->second) {
      if (c.amount <= 0 || !world.quota_required.count(c.id))
        continue;
      if (world.Remaining(c.id) <= 0)
        continue;
      if (!pred(c.id))
        continue;
      return std::make_pair(c.id, (int)c.amount);
    }
    return std::nullopt;
  }

  int UnknownCount(json::Position center, const World &world) const {
    int r = config_.action_scan_radius;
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

  int CountUsefulScanCenters(const World &world) const {
    int r = config_.action_scan_radius;
    std::vector<int> xs = AxisCenters(world.max_x(), r);
    std::vector<int> ys = AxisCenters(world.max_y(), r);
    int n = 0;
    for (int cx : xs)
      for (int cy : ys)
        if (UnknownCount(json::Position{(Kilometer)cx, (Kilometer)cy}, world) >
            0)
          ++n;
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
  std::unordered_map<BotId, Intent> intents_;
  std::unordered_map<json::Position, BotId> mine_reservations_;
  std::unordered_map<json::Position, BotId> scan_reservations_;
  std::unordered_map<BotId, JobId> bot_active_job_;
  Mode last_logged_mode_{Mode::Survey};

  friend struct CommanderPeer;
};

} // namespace miningbots::client

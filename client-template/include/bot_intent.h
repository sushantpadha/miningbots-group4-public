#pragma once

// Per-bot intent state machine (DESIGN v3 §3, §4).
//
// Contract (A1/A2): intents are PURE executors. `Execute` reads World + its own
// data, issues at most one action, advances its own sub-state, and returns a
// Step. It NEVER reassigns or mutates its own storage — the commander owns all
// top-level transitions and clears the bot to Idle when Execute reports Done.
//
//   Step::Issued  — an action was POSTed this tick.
//   Step::Waiting — nothing to do yet (recharging, or Idle); intent unchanged.
//   Step::Done    — the task is complete (or unrecoverable); commander reassigns.
//
// On a successful action POST we read the real job id out of the HTTP response
// and store it on the bot's server-fact BotState, so the commander's gate and
// cancellation detection both run off the true server job id (no sentinel).

#include "json/action_response.h"
#include "pathing.h"
#include "world.h"

#include <algorithm>
#include <glaze/glaze.hpp>
#include <spdlog/spdlog.h>
#include <string>
#include <type_traits>
#include <variant>

namespace miningbots::client {

enum class Step { Issued, Waiting, Done };

struct IntentIdle {};

struct IntentScouting {
  json::Position center{0, 0};
  MovementPlan route;
  enum class Sub { Moving, Scanning } sub{Sub::Moving};
  bool scan_issued{false};
};

struct IntentMovingToMine {
  json::Position tile{0, 0};
  json::Position approach{0, 0};
  ResourceId resource_id{0};
  MovementPlan route;
};

struct IntentMining {
  json::Position tile{0, 0};
  ResourceId resource_id{0};
  bool dig{false}; // mining a blocker to open an enclosure (no quota cap)
  bool issued{false};
  // Upper bound on kg to request this commit: the supply-chain's remaining
  // need for this resource (net of factory stock + cargo in flight). Run 2's
  // analog of the old quota cap. kUnlimited for dig (clear the whole wall).
  int need_cap{1 << 20};
};

struct IntentDelivering {
  // The delivery destination: the factory, or (for miners) the nearest hauler
  // acting as a mobile depot. Named `factory_*` for history; it is just the
  // transfer target bot + its position.
  BotId factory_id{0};
  json::Position factory_pos{0, 0};
  MovementPlan route;
  enum class Sub { Moving, NeedToPick, Transferring } sub{Sub::Moving};
  ResourceId current_resource_id{0};
  int amount_remaining{0};
  // If non-zero, transfer ONLY this resource (e.g. a refinery handing finished
  // Rocket Parts to the assembler while keeping its raws/intermediates local).
  ResourceId only_resource_id{0};
};

struct IntentBuildingBot {
  json::Variant variant{json::Variant::kMiningBot};
  bool issued{false};
};

// Factory crafts one recipe; the server queues further requests. recipe_id
// indexes MapConfig::craft_recipes.
struct IntentCrafting {
  int recipe_id{0};
  bool issued{false};
};

// Mobile-factory / mobile-depot relocation (E4): move the bot to a better
// staging position, then report Done so the commander re-picks a goal there.
struct IntentRelocating {
  json::Position dest{0, 0};
  MovementPlan route;
};

using Intent =
    std::variant<IntentIdle, IntentScouting, IntentMovingToMine, IntentMining,
                 IntentDelivering, IntentBuildingBot, IntentCrafting,
                 IntentRelocating>;

namespace detail {

inline bool IsErrorResponse(const std::string &resp) {
  return resp.starts_with("{\"err");
}

// kBotAlreadyHasJob means our cached job_id lagged the server: the bot is busy.
// Flag it so the commander backs the bot off instead of re-issuing the same
// command every update (the move/mine re-issue loop). Returns true if flagged.
inline bool FlagIfBusy(BotState &state, const std::string &resp) {
  if (resp.find("kBotAlreadyHasJob") != std::string::npos) {
    state.server_busy = true;
    return true;
  }
  return false;
}

// Real server job id from a successful action response; 0 if unparseable.
inline JobId ParseJobId(const std::string &resp) {
  json::ActionResponse r{};
  auto err = glz::read<glz::opts{.error_on_unknown_keys = false}>(r, resp);
  if (err)
    return 0;
  return r.job_id;
}

// Orthogonal/Euclidean range test (matches the server's distance fields).
inline bool WithinDist(json::Position a, json::Position b, int dist) {
  int dx = (int)a.x - (int)b.x;
  int dy = (int)a.y - (int)b.y;
  return dx * dx + dy * dy <= dist * dist;
}

// Issue a Move and record what we learn. On a path-blocked rejection the wall
// is the first step toward `to` (the server rejects at submit time only if the
// first path tile is blocked), so we mark exactly that tile.
template <class Actor>
inline Step IssueMove(Actor &actor, BotState &state, World &world,
                      json::Position to, const char *tag) {
  // Never command a zero-length move — the server rejects it and (with a stale
  // cached position) we would re-issue it every tick forever. If we already
  // believe we're there, this leg is done.
  if (to == state.position)
    return Step::Done;
  std::string resp = actor.Move(to.x, to.y);
  if (IsErrorResponse(resp)) {
    SPDLOG_WARN("{} Move({},{}) rejected: {}", tag, to.x, to.y, resp);
    if (resp.find("kBotAlreadyHasJob") != std::string::npos)
      state.server_busy = true; // cached job_id lagged — back off, don't re-issue
    else if (resp.find("kInvalidMoveBotPathBlocked") != std::string::npos) {
      auto line = BresenhamLine(state.position, to);
      if (!line.empty())
        world.MarkBlocked(line.front());
    } else if (resp.find("kInvalidMoveBotAlreadyAtTargetPosition") !=
               std::string::npos) {
      // The server is authoritative: our cached position lagged and the bot is
      // actually at `to`. Correct it so the route advances next tick instead of
      // re-issuing the same no-op move (this was the move-to-self livelock).
      state.position = to;
    }
    return Step::Done;
  }
  state.job_id = ParseJobId(resp);
  SPDLOG_INFO("bot move ({}) → ({},{})", tag, to.x, to.y);
  return Step::Issued;
}

inline void EraseResourceFromTile(World &world, json::Position tile,
                                  ResourceId id);

// Advance a route past any segments we have already reached.
inline void AdvanceRoute(MovementPlan &route, json::Position pos) {
  while (!route.complete() && pos == route.next())
    route.next_segment_idx++;
}

template <class Actor>
inline Step ExecuteScouting(IntentScouting &s, BotState &state, Actor &actor,
                            World &world) {
  if (s.sub == IntentScouting::Sub::Moving) {
    AdvanceRoute(s.route, state.position);
    // Switch to scanning the instant we're in range — never try to physically
    // enter a center that may turn out to be non-traversable.
    if (world.InScanRange(state.position, s.center, state.variant)) {
      s.sub = IntentScouting::Sub::Scanning;
    } else if (s.route.complete()) {
      // Route ran out before we reached scan range (a move was blocked, or the
      // arrival tile is not actually in range). Do NOT scan from here — that
      // earns a kTargetPositionNotWithinRange reject. Abort and let the
      // commander re-plan a reachable scan next tick.
      return Step::Done;
    } else {
      if (state.energy < world.NextStepMoveEnergy(s.route.next()))
        return Step::Waiting;
      return IssueMove(actor, state, world, s.route.next(), "scout");
    }
  }
  if (s.sub == IntentScouting::Sub::Scanning) {
    if (s.scan_issued)
      return Step::Done;
    // Final range guard: only issue a scan the server will accept.
    if (!world.InScanRange(state.position, s.center, state.variant))
      return Step::Done;
    // Energy guard with a margin: the scout often spends move energy arriving at
    // the scan post, but our state.energy lags that spend by an update — issuing
    // at exactly action_scan_energy then earns kNotEnoughEnergy server-side.
    // Wait until we hold the scan cost plus a one-update movement cushion.
    if (state.energy < world.config().action_scan_energy + world.MaxMoveEnergy())
      return Step::Waiting;
    std::string resp = actor.Scan(s.center.x, s.center.y);
    if (IsErrorResponse(resp)) {
      FlagIfBusy(state, resp); // cached job_id lagged — back off, don't re-issue
      // Out-of-range despite our local check passing → this center is
      // effectively unscannable (edge/walled approach). Blacklist it so the
      // picker stops looping a miner back onto it.
      if (resp.find("kTargetPositionNotWithinRange") != std::string::npos)
        world.MarkScanUnreachable(s.center);
      SPDLOG_WARN("Scan({},{}) from ({},{}) rejected: {}", s.center.x,
                  s.center.y, state.position.x, state.position.y, resp);
      return Step::Done;
    }
    state.job_id = ParseJobId(resp);
    s.scan_issued = true;
    SPDLOG_INFO("bot scan @({},{})", s.center.x, s.center.y);
    return Step::Issued;
  }
  return Step::Done;
}

template <class Actor>
inline Step ExecuteMovingToMine(IntentMovingToMine &s, BotState &state,
                                Actor &actor, World &world) {
  AdvanceRoute(s.route, state.position);
  int mine_dist = world.config().action_mine_max_distance;
  if (WithinDist(state.position, s.tile, mine_dist) ||
      state.position == s.approach || s.route.complete())
    return Step::Done;
  if (state.energy < world.NextStepMoveEnergy(s.route.next()))
    return Step::Waiting;
  Step st = IssueMove(actor, state, world, s.route.next(), "to mine");
  if (st == Step::Done) {
    // The move was rejected (path blocked — IssueMove just marked the wall).
    // Stay committed to this target: re-route around the new obstacle instead
    // of abandoning the goal and ping-ponging onto a different tile next tick.
    MovementPlan reroute =
        BuildMovementPlan(Bfs(state.position, world), s.approach, world);
    if (!reroute.empty()) {
      s.route = std::move(reroute);
      return Step::Waiting; // retry the fresh route next tick
    }
  }
  return st;
}

// Energy reserved (on top of the return-trip estimate) so a hauler isn't
// stranded empty far from the factory.
inline constexpr int kReturnMargin = 80;

// How much to request in a single Mine, computed at ISSUE time from current
// energy. This is the heart of commit-and-wait: the commander commits a bot to
// a target, and the amount adapts to whatever energy the bot has now. An
// expensive resource (e.g. 400-energy Adamantite) simply mines fewer intervals
// per visit — it is never skipped because the bot is "currently poor".
//   - normal mine: cap by the supply-chain's remaining need (`need_cap`), by
//     the bot's free cargo space, and reserve enough energy to haul home.
//   - dig: no need/cargo cap, no return reserve (clearing a wall in place).
// Always mines ≥1 interval when the bot can pay for one, so it never stalls.
inline int MineWant(const BotState &state, const World &world,
                    json::Position tile, ResourceId rid, bool dig,
                    int need_cap) {
  int tile_amt = world.MineableAmount(tile, rid);
  if (tile_amt <= 0)
    return 0;
  int per = std::max<int>(1, world.MineEnergyOf(rid));
  int energy_for_mining = state.energy;
  if (!dig) {
    int rs = std::max(std::abs((int)tile.x - (int)world.factory_pos.x),
                      std::abs((int)tile.y - (int)world.factory_pos.y));
    int reserve = rs * world.MaxMoveEnergy() + kReturnMargin;
    energy_for_mining = std::max(0, (int)state.energy - reserve);
  }
  int intervals = energy_for_mining / per;
  if (intervals == 0 && state.energy >= per)
    intervals = 1; // pay for at least one interval if we can afford it
  int want = std::min(intervals * world.MineAmountOf(rid), tile_amt);
  if (!dig) {
    int carried_total = 0;
    for (const auto &c : state.cargo)
      carried_total += c.amount;
    int free_space = std::max(0, world.CargoCapacity(state.variant) - carried_total);
    want = std::min({want, free_space, std::max(0, need_cap)});
  }
  return std::max(0, want);
}

template <class Actor>
inline Step ExecuteMining(IntentMining &s, BotState &state, Actor &actor,
                          World &world) {
  if (s.issued)
    return Step::Done;
  // The tile must still carry the resource (an opponent may have drained it, or
  // we already dug it clear). Covers both needed-resource and blocker tiles.
  if (world.MineableAmount(s.tile, s.resource_id) <= 0)
    return Step::Done;
  // Commit-and-wait: if we can't pay one interval yet, recharge in place — do
  // NOT abandon the target (that caused the ping-pong livelock / Adamantite
  // starvation).
  if (state.energy < world.MineEnergyOf(s.resource_id))
    return Step::Waiting;
  int want = MineWant(state, world, s.tile, s.resource_id, s.dig, s.need_cap);
  if (want <= 0)
    return Step::Done; // need already satisfied, or cargo full

  std::string resp = actor.Mine(s.tile.x, s.tile.y, s.resource_id,
                                (Kilogram)want);
  if (IsErrorResponse(resp)) {
    SPDLOG_WARN("Mine({},{}) r={} a={} rejected: {}", s.tile.x, s.tile.y,
                s.resource_id, want, resp);
    FlagIfBusy(state, resp); // cached job_id lagged — back off, don't re-issue
    // Server contradicts our world: erase the resource so PickGoal won't
    // re-pick this tile for it (A5 — same as the async cancel handling).
    if (resp.find("kResourceIdNotFound") != std::string::npos)
      EraseResourceFromTile(world, s.tile, s.resource_id);
    return Step::Done;
  }
  state.job_id = ParseJobId(resp);
  s.issued = true;
  SPDLOG_INFO("bot mine ({},{}) r={} a={}{}", s.tile.x, s.tile.y, s.resource_id,
              want, s.dig ? " (dig)" : "");
  return Step::Issued;
}

inline void EraseNeededResource(World &world, json::Position tile,
                                ResourceId id) {
  auto wit = world.resource_tiles.find(tile);
  if (wit == world.resource_tiles.end())
    return;
  auto &chunks = wit->second;
  chunks.erase(std::remove_if(chunks.begin(), chunks.end(),
                              [&](const json::ResourceChunk &c) {
                                return c.id == id;
                              }),
               chunks.end());
  if (chunks.empty())
    world.resource_tiles.erase(wit);
}

inline void EraseResourceFromTile(World &world, json::Position tile,
                                  ResourceId id) {
  EraseNeededResource(world, tile, id);
  auto bit = world.blockers.find(tile);
  if (bit != world.blockers.end() && bit->second.id == id)
    world.blockers.erase(bit);
}

inline bool PickNextDelivery(IntentDelivering &s, const BotState &state,
                             const World &world) {
  // Run 2: a miner/hauler dumps its whole cargo at the depot — the factory
  // aggregates every raw for crafting, so we transfer anything we carry. (On a
  // Run-1 server miners only ever carry quota resources, so this is equivalent
  // to the old quota-gated behaviour.)
  for (const auto &c : state.cargo) {
    if (c.amount <= 0)
      continue;
    if (s.only_resource_id != 0 && c.id != s.only_resource_id)
      continue; // ship only this resource (refinery handing over Rocket Parts)
    if (!world.IsRun2() && !world.quota_required.count(c.id))
      continue;
    s.current_resource_id = c.id;
    s.amount_remaining = c.amount;
    return true;
  }
  return false;
}

template <class Actor>
inline Step ExecuteDelivering(IntentDelivering &s, BotState &state, Actor &actor,
                              World &world) {
  int xfer_dist = world.config().action_transfer_max_distance;
  // Track the factory's LIVE position. A refinery relocates after it is built,
  // so the position captured when this delivery was planned goes stale — the
  // miner then transfers to where the factory used to be and eats a
  // kTargetPositionNotWithinRange. Re-read the current position every tick.
  if (auto it = world.our_bots.find(s.factory_id); it != world.our_bots.end())
    s.factory_pos = it->second.position;
  if (s.sub == IntentDelivering::Sub::Moving) {
    AdvanceRoute(s.route, state.position);
    if (WithinDist(state.position, s.factory_pos, xfer_dist)) {
      s.sub = IntentDelivering::Sub::NeedToPick;
    } else if (s.route.complete()) {
      SPDLOG_WARN("delivering: route ended but not adjacent to factory");
      return Step::Done;
    } else {
      if (state.energy < world.NextStepMoveEnergy(s.route.next()))
        return Step::Waiting;
      return IssueMove(actor, state, world, s.route.next(), "deliver");
    }
  }
  if (s.sub == IntentDelivering::Sub::NeedToPick) {
    if (!PickNextDelivery(s, state, world))
      return Step::Done;
    s.sub = IntentDelivering::Sub::Transferring;
  }
  if (s.sub == IntentDelivering::Sub::Transferring) {
    if (state.energy < world.config().action_transfer_energy_per_interval)
      return Step::Waiting;
    std::string resp = actor.Transfer(s.factory_id, s.factory_pos.x,
                                      s.factory_pos.y, s.current_resource_id,
                                      (Kilogram)s.amount_remaining);
    if (IsErrorResponse(resp)) {
      SPDLOG_WARN("Transfer r={} a={} rejected: {}", s.current_resource_id,
                  s.amount_remaining, resp);
      FlagIfBusy(state, resp); // cached job_id lagged — back off, don't re-issue
      // Local cargo is stale; drop the entry so this tick's re-pick doesn't
      // loop on it (the next BotUpdate overwrites cargo anyway).
      if (resp.find("kResourceIdNotFound") != std::string::npos) {
        auto &cargo = state.cargo;
        cargo.erase(std::remove_if(cargo.begin(), cargo.end(),
                                   [&](const json::ResourceChunk &c) {
                                     return c.id == s.current_resource_id;
                                   }),
                    cargo.end());
      }
      return Step::Done;
    }
    state.job_id = ParseJobId(resp);
    s.sub = IntentDelivering::Sub::NeedToPick; // re-pick after this completes
    SPDLOG_INFO("bot transfer r={} a={}", s.current_resource_id,
                s.amount_remaining);
    return Step::Issued;
  }
  return Step::Done;
}

// Energy a build of `v` costs (per-variant if published, else the global cost).
inline Energy_t BuildEnergyOf(const World &world, json::Variant v) {
  if (const auto *vc = world.config().VariantOf(v); vc && vc->build_energy > 0)
    return vc->build_energy;
  return world.config().action_buildbot_energy;
}

template <class Actor>
inline Step ExecuteBuildingBot(IntentBuildingBot &s, BotState &state,
                               Actor &actor, World &world) {
  if (s.issued)
    return Step::Done;
  if (state.energy < BuildEnergyOf(world, s.variant))
    return Step::Waiting;
  for (const auto &cost : world.config().BuildCost(s.variant)) {
    int have = 0;
    for (const auto &c : state.cargo)
      if (c.id == cost.id)
        have += c.amount;
    if (have < cost.amount)
      return Step::Waiting;
  }
  std::string resp = actor.BuildBot(s.variant);
  if (IsErrorResponse(resp)) {
    SPDLOG_WARN("BuildBot({}) rejected: {}", json::VariantName(s.variant), resp);
    FlagIfBusy(state, resp); // cached job_id lagged — back off, don't re-issue
    return Step::Done;
  }
  state.job_id = ParseJobId(resp);
  s.issued = true;
  SPDLOG_INFO("bot build {}", json::VariantName(s.variant));
  return Step::Issued;
}

template <class Actor>
inline Step ExecuteCrafting(IntentCrafting &s, BotState &state, Actor &actor,
                            World &world) {
  if (s.issued)
    return Step::Done;
  const json::CraftRecipe *recipe = nullptr;
  if (s.recipe_id >= 0 && s.recipe_id < (int)world.config().craft_recipes.size())
    recipe = &world.config().craft_recipes[s.recipe_id];
  if (!recipe)
    return Step::Done;
  if (state.energy < recipe->craft_energy)
    return Step::Waiting;
  for (const auto &in : recipe->inputs) {
    int have = 0;
    for (const auto &c : state.cargo)
      if (c.id == in.id)
        have += c.amount;
    if (have < in.amount)
      return Step::Done; // inputs slipped away (consumed by a prior craft)
  }
  std::string resp = actor.Craft(s.recipe_id);
  if (IsErrorResponse(resp)) {
    SPDLOG_WARN("Craft({}) rejected: {}", s.recipe_id, resp);
    FlagIfBusy(state, resp); // cached job_id lagged — back off, don't re-issue
    return Step::Done;
  }
  state.job_id = ParseJobId(resp);
  s.issued = true;
  SPDLOG_INFO("bot craft recipe {} ({})", s.recipe_id, recipe->name);
  return Step::Issued;
}

template <class Actor>
inline Step ExecuteRelocating(IntentRelocating &s, BotState &state,
                              Actor &actor, World &world) {
  AdvanceRoute(s.route, state.position);
  if (state.position == s.dest || s.route.complete())
    return Step::Done;
  if (state.energy < world.NextStepMoveEnergy(s.route.next()))
    return Step::Waiting;
  return IssueMove(actor, state, world, s.route.next(), "relocate");
}

} // namespace detail

// Pure dispatch (A1): returns a Step; never mutates `intent` itself.
// Templated on the actor type so tests can drive it with a mock that has the
// same Move/Scan/Mine/Transfer/BuildBot surface — no network linkage.
template <class Actor>
inline Step ExecuteIntent(Intent &intent, BotState &state, Actor &actor,
                          World &world) {
  return std::visit(
      [&](auto &s) -> Step {
        using T = std::decay_t<decltype(s)>;
        if constexpr (std::is_same_v<T, IntentIdle>)
          return Step::Waiting;
        else if constexpr (std::is_same_v<T, IntentScouting>)
          return detail::ExecuteScouting(s, state, actor, world);
        else if constexpr (std::is_same_v<T, IntentMovingToMine>)
          return detail::ExecuteMovingToMine(s, state, actor, world);
        else if constexpr (std::is_same_v<T, IntentMining>)
          return detail::ExecuteMining(s, state, actor, world);
        else if constexpr (std::is_same_v<T, IntentDelivering>)
          return detail::ExecuteDelivering(s, state, actor, world);
        else if constexpr (std::is_same_v<T, IntentBuildingBot>)
          return detail::ExecuteBuildingBot(s, state, actor, world);
        else if constexpr (std::is_same_v<T, IntentCrafting>)
          return detail::ExecuteCrafting(s, state, actor, world);
        else if constexpr (std::is_same_v<T, IntentRelocating>)
          return detail::ExecuteRelocating(s, state, actor, world);
        return Step::Waiting;
      },
      intent);
}

} // namespace miningbots::client

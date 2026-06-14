#pragma once

// Production planner (Run 2). Turns the Rocket-Part win condition + the bot
// build plan into a concrete material demand the rest of the strategy can act
// on: how much of each raw to mine, and how many of each intermediate to craft.
//
// This is the supply-chain analog of pathing.h — pure, stateless functions the
// Commander calls each tick. No decisions about WHO does the work live here;
// that is the Commander's job (mining priority, crafting scheduler, builds).
//
// The recipe DAG is read entirely from MapConfig::craft_recipes — nothing about
// Steel/Circuit/Rocket-Part is hardcoded, so a different recipe set just works.
//
// Demand is computed with classic MRP netting: start from the remaining final
// goods, explode each craftable into its inputs in consumer-before-producer
// order, and net every level against what we already hold (factory cargo + cargo
// in flight on our bots). The result:
//   - net_demand[raw]        = kg of that raw still worth mining.
//   - net_demand[intermediate] = units of that intermediate still worth crafting.
//   - craft_target[id]       = how many craft batches of that recipe remain.
//   - gross_demand[id]       = the full project size ignoring inventory (for logs
//                              and the build EV gate).

#include "base_types.h"
#include "json/variant.h"
#include "world.h"

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace miningbots::client {

// How many of each specialised bot we intend to field over the match. Drives
// the intermediate demand that builds consume (Advanced Miners / Haulers /
// Scouts are paid for in Steel / Composite / Circuit).
struct BuildTargets {
  int advanced_miners{0};
  int basic_miners{0};
  int haulers{0};
  int scouts{0};
  int extra_factories{0}; // factories beyond the assembler (400 Vib + 50 Adam ea)
};

struct ProductionPlan {
  std::unordered_map<ResourceId, int> gross_demand; // full project, ignores stock
  std::unordered_map<ResourceId, int> net_demand;   // still required after stock
  std::unordered_map<ResourceId, int> craft_target; // remaining craft batches

  int NetDemand(ResourceId id) const {
    auto it = net_demand.find(id);
    return it == net_demand.end() ? 0 : it->second;
  }
  int GrossDemand(ResourceId id) const {
    auto it = gross_demand.find(id);
    return it == gross_demand.end() ? 0 : it->second;
  }
  int CraftTarget(ResourceId id) const {
    auto it = craft_target.find(id);
    return it == craft_target.end() ? 0 : it->second;
  }
  // Raws (anything the world tracks as mineable) we still need a positive
  // quantity of — the mining priority set.
  bool RawStillNeeded(ResourceId id) const { return NetDemand(id) > 0; }
};

namespace detail {

inline int CeilDiv(int a, int b) { return b <= 0 ? 0 : (a + b - 1) / b; }

// Topological order over craftable outputs such that every consumer is listed
// before the things it consumes (Rocket Part before Steel). Kahn's algorithm on
// the "is an input of" relation, restricted to craftable→craftable edges.
inline std::vector<ResourceId> CraftOrder(const json::MapConfig &config) {
  std::unordered_map<ResourceId, const json::CraftRecipe *> by_output;
  for (const auto &r : config.craft_recipes)
    by_output[r.output_id] = &r;

  std::unordered_map<ResourceId, int> consumers; // how many craftables eat `c`
  for (const auto &[out, recipe] : by_output)
    for (const auto &in : recipe->inputs)
      if (by_output.count(in.id))
        consumers[in.id]++;

  std::vector<ResourceId> ready, order;
  for (const auto &[out, recipe] : by_output)
    if (consumers[out] == 0)
      ready.push_back(out);
  while (!ready.empty()) {
    ResourceId c = ready.back();
    ready.pop_back();
    order.push_back(c);
    for (const auto &in : by_output[c]->inputs)
      if (by_output.count(in.id) && --consumers[in.id] == 0)
        ready.push_back(in.id);
  }
  return order; // any craftable left out of the order is part of a cycle (n/a)
}

// Explode `seed` requirements into per-resource quantities, netting each level
// against `have(id)`. Fills `crafts[id]` with remaining batches per craftable.
template <class HaveFn>
inline std::unordered_map<ResourceId, int>
Explode(const json::MapConfig &config, const std::vector<ResourceId> &order,
        std::unordered_map<ResourceId, int> need, const HaveFn &have,
        std::unordered_map<ResourceId, int> &crafts) {
  for (ResourceId c : order) {
    const json::CraftRecipe *recipe = config.RecipeOf(c);
    if (!recipe)
      continue;
    int still = std::max(0, need[c] - have(c));
    int batches = CeilDiv(still, std::max(1, recipe->output_amount));
    crafts[c] = batches;
    for (const auto &in : recipe->inputs)
      need[in.id] += batches * in.amount;
  }
  // Net the leaves (raws) — and report intermediates as "still to craft" units.
  std::unordered_map<ResourceId, int> demand;
  for (auto &[id, qty] : need) {
    if (config.RecipeOf(id))
      demand[id] = crafts.count(id) ? crafts[id] * config.RecipeOf(id)->output_amount : 0;
    else
      demand[id] = std::max(0, qty - have(id));
  }
  for (const auto &[id, b] : crafts)
    if (!demand.count(id))
      demand[id] = b * std::max(1, config.RecipeOf(id)->output_amount);
  return demand;
}

inline int InFlight(const World &world, ResourceId id) {
  int n = 0;
  for (const auto &[bid, st] : world.our_bots)
    for (const auto &c : st.cargo)
      if (c.id == id)
        n += c.amount;
  return n;
}

} // namespace detail

inline ProductionPlan BuildProductionPlan(const World &world,
                                          const BuildTargets &targets) {
  ProductionPlan plan;
  const json::MapConfig &config = world.config();

  // Run-1 fallback: no recipes → demand is simply the remaining raw quota, net
  // of cargo already in flight (so a bot carrying the finishing kg stops mining).
  if (!world.IsRun2()) {
    for (const auto &[id, req] : world.quota_required) {
      plan.gross_demand[id] = req;
      plan.net_demand[id] =
          std::max(0, world.Remaining(id) - detail::InFlight(world, id));
    }
    return plan;
  }

  std::vector<ResourceId> order = detail::CraftOrder(config);

  auto add_build_seed = [&](std::unordered_map<ResourceId, int> &need,
                            json::Variant v, int count) {
    if (count <= 0)
      return;
    for (const auto &cost : config.BuildCost(v))
      need[cost.id] += cost.amount * count;
  };

  // --- gross: full project, zero inventory (project size / EV reference) ----
  std::unordered_map<ResourceId, int> gseed;
  for (const auto &w : config.win_condition)
    if (w.amount > 0)
      gseed[w.id] += w.amount;
  add_build_seed(gseed, json::Variant::kAdvancedMinerBot, targets.advanced_miners);
  add_build_seed(gseed, json::Variant::kMiningBot, targets.basic_miners);
  add_build_seed(gseed, json::Variant::kHaulerBot, targets.haulers);
  add_build_seed(gseed, json::Variant::kScoutBot, targets.scouts);
  add_build_seed(gseed, json::Variant::kFactoryBot, targets.extra_factories);
  std::unordered_map<ResourceId, int> gcrafts;
  plan.gross_demand =
      detail::Explode(config, order, gseed, [](ResourceId) { return 0; }, gcrafts);

  // --- net: remaining work, netted against factory cargo + cargo in flight --
  std::unordered_map<ResourceId, int> nseed;
  for (const auto &w : config.win_condition)
    if (w.amount > 0)
      nseed[w.id] += w.amount; // held finals are netted by `have` below
  add_build_seed(nseed, json::Variant::kAdvancedMinerBot,
                 targets.advanced_miners - world.CountVariant(json::Variant::kAdvancedMinerBot));
  add_build_seed(nseed, json::Variant::kMiningBot,
                 targets.basic_miners - world.CountVariant(json::Variant::kMiningBot));
  add_build_seed(nseed, json::Variant::kHaulerBot,
                 targets.haulers - world.CountVariant(json::Variant::kHaulerBot));
  add_build_seed(nseed, json::Variant::kScoutBot,
                 targets.scouts - world.CountVariant(json::Variant::kScoutBot));
  // Factories beyond the assembler (CountVariant includes the assembler itself).
  add_build_seed(nseed, json::Variant::kFactoryBot,
                 targets.extra_factories -
                     std::max(0, world.CountVariant(json::Variant::kFactoryBot) - 1));
  auto have = [&](ResourceId id) {
    // InFlight already sums EVERY one of our bots' cargo — including the factory
    // bots. Adding FactoryHolding on top double-counts the assembler's stock, so
    // the plan thought the quota was met at HALF the target (e.g. 10/20 Rocket
    // Parts) and shut the chain off. Total holdings = InFlight alone.
    return detail::InFlight(world, id);
  };
  plan.net_demand = detail::Explode(config, order, nseed, have, plan.craft_target);

  return plan;
}

} // namespace miningbots::client

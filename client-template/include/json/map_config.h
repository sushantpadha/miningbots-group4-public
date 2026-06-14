#pragma once

#include "../base_types.h"
#include "json/craft_recipe.h"
#include "json/resource_chunk.h"
#include "json/resource_config.h"
#include "json/terrain_config.h"
#include "json/variant.h"
#include "json/variant_config.h"

#include <array>
#include <map>
#include <vector>

namespace miningbots::json {

struct PlayerResources {
  size_t num_factory_bots;
  size_t num_mining_bots;
};

struct MapConfig {
  Kilometer max_x{20};
  Kilometer max_y{20};

  size_t min_players_to_start_game{1};
  size_t max_players{4};
  size_t max_bots_per_player{200};

  Energy_t max_bot_energy{1000};
  Microsecond energy_recharge_interval{640000};
  Energy_t energy_recharge_per_interval{200};

  Microsecond action_scan_interval{64000};
  Energy_t action_scan_energy{400};
  Kilometer action_scan_radius{1};
  Kilometer action_scan_max_distance{5};

  Kilometer action_mine_max_distance{1};

  Microsecond action_transfer_interval{128000};
  Energy_t action_transfer_energy_per_interval{100};
  Kilogram action_transfer_amount_per_interval{60};
  Kilometer action_transfer_max_distance{1};

  Microsecond action_buildbot_interval{2048000};
  Energy_t action_buildbot_energy{1000};

  Microsecond action_explode_interval{32000};
  Energy_t action_explode_minimum_energy{200};
  Energy_t action_explode_energy_per_radius{300};

  // const MilliSecond kTickInterval = 784;
  // const MilliSecond kTickInterval = 1024;
  MilliSecond tick_interval{32};

  std::vector<TerrainConfig> terrain_configs{{}};
  std::vector<ResourceConfig> resource_configs{{}};
  std::vector<ResourceChunk> win_condition{{}};
  std::map<Variant, std::vector<ResourceChunk>> action_buildbot_resource_cost{
      {Variant::kMiningBot, {{.id = 1, .amount = 50}}}};
  // Server sends this as a 2-element array [num_factory_bots, num_mining_bots].
  std::array<size_t, 2> initial_resources{1, 2};

  // Run 2: crafting recipes (index == recipe_id) and per-variant stats. Empty
  // on a Run-1 server, which the strategy detects to fall back to raw mining.
  std::vector<CraftRecipe> craft_recipes;
  std::vector<VariantConfig> variant_configs;

  const std::vector<ResourceChunk> &MiningBotBuildCost() const {
    return action_buildbot_resource_cost.at(Variant::kMiningBot);
  }

  // Build cost for any variant; empty vector if the server didn't publish one
  // (so a caller can treat the variant as unbuildable this match).
  static const std::vector<ResourceChunk> kNoCost;
  const std::vector<ResourceChunk> &BuildCost(Variant v) const {
    auto it = action_buildbot_resource_cost.find(v);
    return it == action_buildbot_resource_cost.end() ? kNoCost : it->second;
  }

  // Stats for a variant, or nullptr if the server published none (Run-1).
  const VariantConfig *VariantOf(Variant v) const {
    for (const auto &vc : variant_configs)
      if (vc.variant == v)
        return &vc;
    return nullptr;
  }

  // The recipe that produces `output_id`, or nullptr if none.
  const CraftRecipe *RecipeOf(ResourceId output_id) const {
    for (const auto &r : craft_recipes)
      if (r.output_id == output_id)
        return &r;
    return nullptr;
  }
};

inline const std::vector<ResourceChunk> MapConfig::kNoCost{};

} // namespace miningbots::json

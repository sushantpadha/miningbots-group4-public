#pragma once

#include "../base_types.h"
#include "json/resource_chunk.h"

#include <string>
#include <vector>

namespace miningbots::json {

// A factory crafting recipe (Run 2). `recipe_id` is the index of this entry in
// MapConfig::craft_recipes — that index is what /craft expects.
struct CraftRecipe {
  std::string name{""};
  ResourceId output_id{0};
  int output_amount{1};
  std::vector<ResourceChunk> inputs;
  Energy_t craft_energy{0};
  Microsecond craft_time{0};
};

} // namespace miningbots::json

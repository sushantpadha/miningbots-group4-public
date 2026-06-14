#pragma once

#include "../base_types.h"

namespace miningbots::json {

// /craft request (Run 2). recipe_id indexes MapConfig::craft_recipes. Only a
// factory bot may craft.
struct ActionCraftRequest {
  GameId game_id;
  PlayerId player_id;
  Key_t player_key;
  BotId bot_id;
  int recipe_id;
};

} // namespace miningbots::json

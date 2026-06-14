#pragma once

#include "position.h"

#include <string>

namespace miningbots::json {

struct ActionBuildBotRequest {
  GameId game_id;
  PlayerId player_id;
  Key_t player_key;
  BotId bot_id;
  // Run 2: which variant to build (wire name, e.g. "kAdvancedMinerBot"). A
  // Run-1 server ignores the extra field and builds a mining bot.
  std::string variant{"kMiningBot"};
};

} // namespace miningbots::json

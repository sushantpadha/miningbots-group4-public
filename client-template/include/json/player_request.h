#pragma once

#include "../base_types.h"

namespace miningbots::json {

struct PlayerRequest {
  GameId game_id;
  std::vector<PlayerId> player_ids;
};

} // namespace miningbots::json

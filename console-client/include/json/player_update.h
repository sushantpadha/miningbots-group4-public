#pragma once

#include "../base_types.h"

#include <string>

namespace miningbots::json {

struct PlayerUpdate {
  GameId game_id{0};
  PlayerId id{0};
  std::string name{"unassigned"};
};

} // namespace miningbots::json
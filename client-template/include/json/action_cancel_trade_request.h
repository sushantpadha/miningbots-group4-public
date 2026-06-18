#pragma once

#include "base_types.h"

namespace miningbots::json {

// /cancel_order request (Run 3). Cancels a resting order owned by this player
// and refunds its escrow to the owning factory bot.
struct ActionCancelTradeRequest {
  GameId game_id;
  PlayerId player_id;
  Key_t player_key;
  Id order_id;
};

} // namespace miningbots::json

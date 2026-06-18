#pragma once

#include "base_types.h"

namespace miningbots::json {

// /buy and /sell request (Run 3). The bot_id must be a factory bot. Trades
// resource_id for granite (id 0). quantity = units to buy/sell; limit_price =
// most granite/unit willing to pay (buy) or least to accept (sell).
struct ActionTradeRequest {
  GameId game_id;
  PlayerId player_id;
  Key_t player_key;
  BotId bot_id;
  ResourceId resource_id;
  int quantity;
  int limit_price;
};

} // namespace miningbots::json

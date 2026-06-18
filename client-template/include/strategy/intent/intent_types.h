#pragma once

// Intent data types (DESIGN v3 §3). Pure data: the per-bot task records and the
// `Intent` variant the commander assigns and the executor (bot_intent.h) runs.
// Split out from the execution logic so an alternate executor can reuse the same
// task vocabulary.

#include "pathing.h"
#include "world.h"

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

// Run 3 market trade (factory bots only). is_buy=false → sell. limit_price is
// granite/unit (max to pay for buy, min to accept for sell).
struct IntentTrade {
  ResourceId resource_id{0};
  int quantity{0};
  int limit_price{0};
  bool is_buy{true};
  bool issued{false};
};

using Intent =
    std::variant<IntentIdle, IntentScouting, IntentMovingToMine, IntentMining,
                 IntentDelivering, IntentBuildingBot, IntentCrafting,
                 IntentRelocating, IntentTrade>;

} // namespace miningbots::client

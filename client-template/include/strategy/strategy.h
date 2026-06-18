#pragma once

// Centralised strategy — top-level orchestrator (DESIGN v3 §2).
//
// Per update: ingest server state into World, then the Commander assigns
// intents to idle bots and executes them.

#include "base_client/bot.h"
#include "commander.h"
#include "json/map_config.h"
#include "json/trade_config.h"
#include "json/update.h"
#include "market.h"
#include "trade_commander.h"
#include "world.h"

#include <cstdlib>
#include <optional>
#include <spdlog/spdlog.h>
#include <vector>

namespace miningbots::client {

class Strategy {
public:
  // `market` is non-null only in bigtrader mode (the /trades ws is wired up).
  // With BIGTRADER set we run the TradeCommander; otherwise the default Commander.
  Strategy(Server * /*server_api*/, const json::MapConfig &config,
           const json::TradeConfig &trade_config = {}, Market *market = nullptr)
      : world_(config), commander_(config, trade_config), market_(market) {
    if (std::getenv("BIGTRADER") != nullptr) {
      trade_commander_.emplace(config, trade_config, market);
      SPDLOG_INFO("strategy: BIGTRADER mode — using TradeCommander");
    }
  }

  void OnUpdate(const json::Update &update, std::vector<Bot> &bots) {
    world_.Ingest(update);
    if (trade_commander_)
      trade_commander_->Tick(world_, bots);
    else
      commander_.Tick(world_, bots);
    LogSnapshot();
  }

private:
  void LogSnapshot() const {
    SPDLOG_INFO("world: bots={} resources={} enemies={} factory={}@({},{})",
                world_.our_bots.size(), world_.resource_tiles.size(),
                world_.enemy_bots.size(), world_.factory_id,
                world_.factory_pos.x, world_.factory_pos.y);
  }

  World world_;
  Commander commander_;
  Market *market_{nullptr}; // bigtrader only; nullptr in default mode
  std::optional<TradeCommander> trade_commander_; // set iff BIGTRADER
};

} // namespace miningbots::client

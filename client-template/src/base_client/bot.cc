#include "base_client/server_http_library.h"
#include "base_client/bot.h"
#include "json/action_move_request.h"
#include "json/action_scan_request.h"
#include "json/action_mine_request.h"
#include "json/action_transfer_request.h"
#include "json/action_build_bot.h"
#include "json/action_craft_request.h"
#include "json/action_explode_request.h"
#include "json/action_trade_request.h"
#include "json/action_cancel_trade_request.h"
#include "json/resource_chunk.h"
#include "json/variant.h"
#include "glaze/glaze.hpp"
#include <spdlog/spdlog.h>
#include "spdlog/fmt/bundled/core.h"
#include "base_types.h"

namespace miningbots::client {
    Bot::Bot(Server* server_api,BotId bot_id,PlayerId player_id,Key_t player_key,GameId game_id){
      server_api_=server_api;
      bot_id_=bot_id;
      player_id_=player_id;
      player_key_=player_key;
      game_id_=game_id;
      miningbots::json::BotUpdate initial_update{};
      last_update_=initial_update;
      last_update_.id=bot_id;
      last_update_.player_id=player_id;
    }
    void Bot::SetLastUpdate(miningbots::json::BotUpdate bot_update){
      last_update_.current_energy=bot_update.current_energy;
      last_update_.position=bot_update.position;
      last_update_.cargo=bot_update.cargo;
      last_update_.variant=bot_update.variant;
      updated_since_last_read_=true;
    }
    miningbots::json::BotUpdate Bot::GetLastUpdate(){
      updated_since_last_read_=false;
      return last_update_;
    }
    std::string Bot::Move(Kilometer x,Kilometer y){
      miningbots::json::ActionMoveRequest request;
      request.bot_id=bot_id_;
      request.game_id=game_id_;
      request.player_id=player_id_;
      request.player_key=player_key_;
      miningbots::json::Position target_position;
      target_position.x=x;
      target_position.y=y;
      request.target_position=target_position;
      std::string json_str=glz::write_json(request);
      SPDLOG_INFO("Request: {}",json_str);
      return server_api_->send_move_request(json_str);
    }
    std::string Bot::Scan(Kilometer x,Kilometer y){
      miningbots::json::ActionScanRequest request;
      request.bot_id=bot_id_;
      request.game_id=game_id_;
      request.player_id=player_id_;
      request.player_key=player_key_;
      miningbots::json::Position target_position;
      target_position.x=x;
      target_position.y=y;
      request.target_position=target_position;
      std::string json_str=glz::write_json(request);
      SPDLOG_INFO("Request: {}",json_str);
      return server_api_->send_scan_request(json_str);
    }
    std::string Bot::Mine(Kilometer x,Kilometer y,ResourceId chunk_id,Kilogram amount){
      miningbots::json::ActionMineRequest request;
      request.bot_id=bot_id_;
      request.game_id=game_id_;
      request.player_id=player_id_;
      request.player_key=player_key_;
      miningbots::json::Position target_position;
      target_position.x=x;
      target_position.y=y;
      request.target_position=target_position;
      miningbots::json::ResourceChunk target_chunk;
      target_chunk.id=chunk_id;
      target_chunk.amount=amount;
      request.target_chunk=target_chunk;
      std::string json_str=glz::write_json(request);
      SPDLOG_INFO("Request: {}",json_str);
      return server_api_->send_mine_request(json_str);
    }
    std::string Bot::Transfer(BotId target,Kilometer target_x,Kilometer target_y,ResourceId chunk_id,Kilogram amount){
      miningbots::json::ActionTransferRequest request;
      request.bot_id=bot_id_;
      request.game_id=game_id_;
      request.player_id=player_id_;
      request.player_key=player_key_;
      request.target_id=target;
      miningbots::json::Position target_position;
      target_position.x=target_x;
      target_position.y=target_y;
      request.target_position=target_position;
      miningbots::json::ResourceChunk target_chunk;
      target_chunk.id=chunk_id;
      target_chunk.amount=amount;
      request.target_chunk=target_chunk;
      std::string json_str=glz::write_json(request);
      SPDLOG_INFO("Request: {}",json_str);
      return server_api_->send_transfer_request(json_str);
    }
    std::string Bot::BuildBot(miningbots::json::Variant variant){
      miningbots::json::ActionBuildBotRequest request;
      request.bot_id=bot_id_;
      request.game_id=game_id_;
      request.player_id=player_id_;
      request.player_key=player_key_;
      request.variant=miningbots::json::VariantName(variant);
      std::string json_str=glz::write_json(request);
      SPDLOG_INFO("Request: {}",json_str);
      return server_api_->send_build_bot_request(json_str);
    }
    std::string Bot::Craft(int recipe_id){
      miningbots::json::ActionCraftRequest request;
      request.bot_id=bot_id_;
      request.game_id=game_id_;
      request.player_id=player_id_;
      request.player_key=player_key_;
      request.recipe_id=recipe_id;
      std::string json_str=glz::write_json(request);
      SPDLOG_INFO("Request: {}",json_str);
      return server_api_->send_craft_request(json_str);
    }
    std::string Bot::Explode(){
      miningbots::json::ActionExplodeRequest request;
      request.bot_id=bot_id_;
      request.game_id=game_id_;
      request.player_id=player_id_;
      request.player_key=player_key_;
      std::string json_str=glz::write_json(request);
      SPDLOG_INFO("Request: {}",json_str);
      return server_api_->send_explode_request(json_str);
    }
    std::string Bot::Buy(ResourceId resource_id,int quantity,int limit_price){
      miningbots::json::ActionTradeRequest request;
      request.bot_id=bot_id_;
      request.game_id=game_id_;
      request.player_id=player_id_;
      request.player_key=player_key_;
      request.resource_id=resource_id;
      request.quantity=quantity;
      request.limit_price=limit_price;
      std::string json_str=glz::write_json(request);
      SPDLOG_INFO("Request: {}",json_str);
      return server_api_->send_buy_request(json_str);
    }
    std::string Bot::Sell(ResourceId resource_id,int quantity,int limit_price){
      miningbots::json::ActionTradeRequest request;
      request.bot_id=bot_id_;
      request.game_id=game_id_;
      request.player_id=player_id_;
      request.player_key=player_key_;
      request.resource_id=resource_id;
      request.quantity=quantity;
      request.limit_price=limit_price;
      std::string json_str=glz::write_json(request);
      SPDLOG_INFO("Request: {}",json_str);
      return server_api_->send_sell_request(json_str);
    }
    std::string Bot::CancelOrder(Id order_id){
      miningbots::json::ActionCancelTradeRequest request;
      request.game_id=game_id_;
      request.player_id=player_id_;
      request.player_key=player_key_;
      request.order_id=order_id;
      std::string json_str=glz::write_json(request);
      SPDLOG_INFO("Request: {}",json_str);
      return server_api_->send_cancel_order_request(json_str);
    }
}
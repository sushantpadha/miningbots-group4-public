#include "base_types.h"
#include "utils.h"
#include <spdlog/spdlog.h>
#include "spdlog/fmt/bundled/core.h"
#include <cpr/cpr.h>
#include "glaze/glaze.hpp"
#include "base_client/server_http_library.h"
#include "base_client/player.h"
#include "base_client/bot.h"
#include "client/connection.h"
#include "json/join_game_request.h"
#include "json/join_game_response.h"
#include "json/client_subscribe_request.h"
#include <memory>

namespace miningbots::client {
    Player::Player(Server* server_api,GameId game_id,Key_t player_key,std::string player_name,ix::OnMessageCallback websocket_message_callback){
        server_api_=server_api;
        miningbots::json::JoinGameRequest join_game_request;
        game_id_=join_game_request.game_id=game_id;
        player_key_=join_game_request.player_key=player_key;
        player_name_=join_game_request.player_name=player_name;
        std::string json_str=glz::write_json(join_game_request);
        json_str=server_api->send_join_game_request(json_str);
        ThrowExceptionIfError(json_str);
        miningbots::json::JoinGameResponse join_game_response=ReadJson<miningbots::json::JoinGameResponse>(json_str);
        player_id_=join_game_response.player_id;
        SPDLOG_INFO(player_id_);
        callback_=websocket_message_callback;
    }
    std::shared_ptr<Bot> Player::_FederateBot(BotId bot_id){
        return std::make_shared<Bot>(server_api_,bot_id,player_id_,player_key_,game_id_);
    }

    void Player::Start(){
        websocket=std::make_shared<Connection>(server_api_->security_enabled_,server_api_->hostname_,server_api_->port_,kPlayerWebsocket,callback_);
        miningbots::json::ClientSubscribeRequest client_subscribe_request;
        client_subscribe_request.game_id=game_id_;
        client_subscribe_request.player_key=player_key_;
        client_subscribe_request.player_id=player_id_;
        websocket->sendWSText(glz::write_json(client_subscribe_request));
    }
} // namespace miningbots::client

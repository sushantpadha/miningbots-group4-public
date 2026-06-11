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

extern void ThrowExceptionIfError(std::string_view response_text);

namespace miningbots::client {
    Player::Player(Server* server_api,GameId game_id,Key_t player_key,std::string player_name){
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
    }
    Bot* Player::_FederateBot(BotId bot_id){
        Bot bot(server_api_,bot_id,player_id_,player_key_,game_id_);
        return nullptr;
    }
    void Player::SubscribeWebSocket(Connection* websocket){
        miningbots::json::ClientSubscribeRequest client_subscribe_request;
        client_subscribe_request.game_id=game_id_;
        client_subscribe_request.player_key=player_key_;
        client_subscribe_request.player_id=player_id_;
        websocket->sendWSText(glz::write_json(client_subscribe_request));
        websocket_=websocket;
    }
    void Player::Resubscribe(){
        if (websocket_) SubscribeWebSocket(websocket_);
    }
} // namespace miningbots::client

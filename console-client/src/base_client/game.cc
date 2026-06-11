#include "base_types.h"
#include "json/player_update.h"
#include "json/player_request.h"
#include "json/map_config.h"
#include <vector>
#include "utils.h"
#include <cpr/cpr.h>
#include "glaze/glaze.hpp"
#include "base_client/server_http_library.h"
#include "base_client/game.h"

namespace miningbots::client {
    Game::Game(Server* server_api,GameId game_id){
        server_api_=server_api;
        game_id_=game_id;
    }
    std::string Game::RestartGame(){
        return server_api_->send_restart_game_request(glz::write_json(game_id_));
    }
    miningbots::json::PlayerUpdate Game::GetPlayerInfo(PlayerId player_id){
        miningbots::json::PlayerRequest players_request;
        players_request.game_id=game_id_;
        players_request.player_ids=std::vector<PlayerId>(1,player_id);
        std::string json_str=glz::write_json(players_request);
        std::string response_text=server_api_->send_players_request(json_str);
        auto player_list=ReadJson<std::vector<miningbots::json::PlayerUpdate>>(response_text);
        if (player_list.size()==0) {
            throw std::runtime_error("Player not found");
        } else {
            return player_list.at(0);
        }
    }
    miningbots::json::MapConfig Game::GetMapConfig(){
        std::string response=server_api_->send_map_config_request(glz::write_json(game_id_));
        ThrowExceptionIfError(response);
        return ReadJson<miningbots::json::MapConfig>(response);
    }
} // namespace miningbots::client

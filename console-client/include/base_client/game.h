#ifndef GAME_API_H
#define GAME_API_H
#include "base_types.h"
#include "base_client/server_http_library.h"
#include "json/player_update.h"
#include "json/map_config.h"
namespace miningbots::client {
    class Game {
        private:
        Server* server_api_;
        public:
        GameId game_id_;
        Game(Server* server_api,GameId game_id);
        std::string RestartGame();
        miningbots::json::PlayerUpdate GetPlayerInfo(PlayerId player_id);
        miningbots::json::MapConfig GetMapConfig();
    };
}
#endif
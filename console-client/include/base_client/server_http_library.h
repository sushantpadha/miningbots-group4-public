#ifndef SERVER_HTTP_API_H
#define SERVER_HTTP_API_H
#include "base_types.h"
#include "json/game_update.h"
#include <vector>
namespace miningbots::client {
    class Server{
        std::string protocol_;
        public:
        std::string hostname_;
        int port_;
        bool security_enabled_;
        Server(std::string hostname,unsigned int port,bool security);
        std::string send_games_request();
        std::vector<miningbots::json::GameUpdate> GetGamesList();
        std::vector<miningbots::json::GameUpdate> GetGamesList(std::string* response_text);
        std::string send_map_config_request(std::string game_id);
        std::string send_players_request(std::string json_str);
        std::string send_move_request(std::string json_str);
        std::string send_scan_request(std::string json_str);
        std::string send_mine_request(std::string json_str);
        std::string send_join_game_request(std::string json_str);
        std::string send_build_bot_request(std::string json_str);
        std::string send_transfer_request(std::string json_str);
        std::string send_restart_game_request(std::string game_id);
    };
}
#endif

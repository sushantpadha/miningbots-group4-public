#ifndef SERVER_HTTP_API_H
#define SERVER_HTTP_API_H
#include "base_types.h"
#define DECLARE_PLAYER_CONNECTION(player,server_api,websocket_message_callback) miningbots::client::Connection _player_websocket(server_api.security_enabled_,server_api.hostname_,server_api.port_,kPlayerWebsocket,websocket_message_callback);player.SubscribeWebSocket(&_player_websocket)
namespace miningbots::client {
    class Server{
        std::string protocol_;
        public:
        std::string hostname_;
        int port_;
        bool security_enabled_;
        Server(std::string hostname,unsigned int port,bool security);
        std::string send_games_request();
        std::string send_map_config_request(std::string game_id);
        std::string send_players_request(std::string json_str);
        std::string send_move_request(std::string json_str);
        std::string send_scan_request(std::string json_str);
        std::string send_mine_request(std::string json_str);
        std::string send_join_game_request(std::string json_str);
        std::string send_build_bot_request(std::string json_str);
        std::string send_craft_request(std::string json_str);
        std::string send_explode_request(std::string json_str);
        std::string send_transfer_request(std::string json_str);
        std::string send_restart_game_request(std::string game_id);
        // Run 3 market economy
        std::string send_trade_config_request();
        std::string send_buy_request(std::string json_str);
        std::string send_sell_request(std::string json_str);
        std::string send_cancel_order_request(std::string json_str);
    };
}
#endif

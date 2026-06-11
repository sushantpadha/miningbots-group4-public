#ifndef PLAYER_API_H
#define PLAYER_API_H
#include "base_types.h"
#include "base_client/bot.h"
#include "client/connection.h"
#include "base_client/server_http_library.h"
#include <memory>

namespace miningbots::client {
    class Player {
        private:
        Server* server_api_;
        std::shared_ptr<Connection> websocket;
        ix::OnMessageCallback callback_;
        public:
        PlayerId player_id_;
        GameId game_id_;
        Key_t player_key_;
        std::string player_name_;
        Player(Server* server_api,GameId game_id,Key_t player_key,std::string player_name,ix::OnMessageCallback websocket_message_callback);
        std::shared_ptr<Bot> _FederateBot(BotId bot_id);
        void Start();
    };
}
#endif

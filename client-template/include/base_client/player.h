#ifndef PLAYER_API_H
#define PLAYER_API_H
#include "base_types.h"
#include "base_client/bot.h"
#include "client/connection.h"
#include "base_client/server_http_library.h"
namespace miningbots::client {
    class Player {
        private:
        Server* server_api_;
        Connection* websocket_;
        public:
        PlayerId player_id_;
        GameId game_id_;
        Key_t player_key_;
        std::string player_name_;
        Player(Server* server_api,GameId game_id,Key_t player_key,std::string player_name);
        Bot* _FederateBot(BotId bot_id);
        void SubscribeWebSocket(Connection* websocket);
        // Re-send the subscribe message on the most recently bound websocket.
        // Use after an automatic ix-websocket reconnect to re-establish the
        // server-side subscription (server keeps no state across WS sessions).
        void Resubscribe();
    };
}
#endif
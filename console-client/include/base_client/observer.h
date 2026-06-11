#ifndef OBSERVER_API_H
#define OBSERVER_API_H
#include "base_types.h"
#include "client/connection.h"
#include "base_client/server_http_library.h"
#include <memory>
namespace miningbots::client {
    class Observer {
        private:
        Server* server_api_;
        std::shared_ptr<Connection> websocket;
        ix::OnMessageCallback callback_;
        public:
        PlayerId observer_id_;
        GameId game_id_;
        Key_t observer_key_;
        std::string observer_name_;
        Observer(Server* server_api,GameId game_id,Key_t observer_key,std::string observer_name,ix::OnMessageCallback websocket_message_callback);
        void Start();
   };
}
#endif

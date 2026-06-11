#include "base_types.h"
#include "utils.h"
#include <spdlog/spdlog.h>
#include "spdlog/fmt/bundled/core.h"
#include <cpr/cpr.h>
#include "glaze/glaze.hpp"
#include "base_client/server_http_library.h"
#include "base_client/observer.h"
#include "client/connection.h"
#include "json/join_game_request.h"
#include "json/join_game_response.h"
#include "json/observer_subscribe_request.h"
#include <memory>

namespace miningbots::client {
    Observer::Observer(Server* server_api,GameId game_id,Key_t observer_key,std::string observer_name,ix::OnMessageCallback websocket_message_callback) {
        server_api_=server_api;
        game_id_=game_id;
        observer_key_=observer_key;
        observer_name_=observer_name;
        callback_=websocket_message_callback;
    }
    
    void Observer::Start(){
        websocket=std::make_shared<Connection>(server_api_->security_enabled_,server_api_->hostname_,server_api_->port_,kObserverWebsocket,callback_);
        miningbots::json::ObserverSubscribeRequest observer_subscribe_request;
        game_id_=observer_subscribe_request.game_id=game_id_;
        observer_subscribe_request.observer_key=observer_key_;
        observer_subscribe_request.observer_name=observer_name_;
        std::string json_str=glz::write_json(observer_subscribe_request);
        websocket->sendWSText(json_str);
    }
} // namespace miningbots::client


#include "base_types.h"
#include <spdlog/spdlog.h>
#include "spdlog/fmt/bundled/core.h"
#include <cpr/cpr.h>
#include "base_client/server_http_library.h"
#include "base_client/trade_breaker.h"

namespace miningbots::client {
    Server::Server(std::string hostname,unsigned int port,bool security){
        if(port<1 || port>65535){
            SPDLOG_ERROR(port);
            throw std::out_of_range("port number");
        }
        hostname_=hostname;
        security_enabled_=security;
        protocol_=security?"https":"http";
        port_=port;
    }
    std::string Server::send_games_request(){
        auto response = cpr::Get(cpr::Url{fmt::format("{}://{}:{}/games", protocol_, hostname_, port_)});
        return response.text;
    }
    std::string Server::send_map_config_request(std::string game_id){
        auto response = cpr::Get(cpr::Url{fmt::format("{}://{}:{}/map_config", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"game_id",game_id},
            });
        return response.text;    
    }
    std::string Server::send_players_request(std::string json_str){
        auto response = cpr::Get(cpr::Url{fmt::format("{}://{}:{}/players", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request",json_str},
            });
        return response.text; 
    }
    std::string Server::send_move_request(std::string json_str){
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/move", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            });
        return response.text;    
    }
    std::string Server::send_scan_request(std::string json_str){
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/scan", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            });
        return response.text;    
    }
    std::string Server::send_mine_request(std::string json_str){
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/mine", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            });
        return response.text;    
    }
    std::string Server::send_join_game_request(std::string json_str){
        auto response = cpr::Put(cpr::Url{fmt::format("{}://{}:{}/join_game", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            });
        return  response.text;
    }
    std::string Server::send_build_bot_request(std::string json_str){
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/build_bot", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            });
        return response.text;
    }
    std::string Server::send_craft_request(std::string json_str){
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/craft", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            });
        return response.text;
    }
    std::string Server::send_explode_request(std::string json_str){
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/explode", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            });
        return response.text;
    }
    std::string Server::send_transfer_request(std::string json_str){
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/transfer", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            });
        return response.text;    
    }
    std::string Server::send_restart_game_request(std::string game_id){
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/restart_game", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"game_id", game_id},
            });
        return response.text;
    }
    // Trade endpoints get a hard timeout: they run on the websocket callback
    // thread, and a Run-3 market endpoint that hangs / 404s on the real server
    // would otherwise block that thread forever and FREEZE the bot (observed in
    // live Run-3 games). A timeout makes a dead market a no-op, not a hang.
    std::string Server::send_trade_config_request(){
        auto response = cpr::Get(cpr::Url{fmt::format("{}://{}:{}/trade_config", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Timeout{2000});
        return response.text;
    }
    std::string Server::send_buy_request(std::string json_str){
        if (miningbots::TradeBreaker::Dead()) return ""; // market dead — fail fast
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/buy", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            },
            cpr::Timeout{1500});
        if (response.text.empty()) miningbots::TradeBreaker::Fail();
        else miningbots::TradeBreaker::Ok();
        return response.text;
    }
    std::string Server::send_sell_request(std::string json_str){
        if (miningbots::TradeBreaker::Dead()) return "";
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/sell", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            },
            cpr::Timeout{1500});
        if (response.text.empty()) miningbots::TradeBreaker::Fail();
        else miningbots::TradeBreaker::Ok();
        return response.text;
    }
    std::string Server::send_cancel_order_request(std::string json_str){
        auto response = cpr::Post(cpr::Url{fmt::format("{}://{}:{}/cancel_order", protocol_, hostname_, port_)},
            cpr::Header{{"Content-Type", "application/json"}},
            cpr::Parameters{
                {"request", json_str},
            },
            cpr::Timeout{1500});
        return response.text;
    }
}

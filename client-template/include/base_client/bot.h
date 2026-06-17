#ifndef BOT_API_H
#define BOT_API_H
#include "base_client/server_http_library.h"
#include "base_types.h"
#include "json/bot_update.h"
#include "json/variant.h"

namespace miningbots::client {
    class Bot {
        private:
        Server* server_api_;
        PlayerId player_id_;
        Key_t player_key_;
        GameId game_id_;
        public:
        BotId bot_id_;
        bool updated_since_last_read_;
        miningbots::json::BotUpdate last_update_;
        Bot(Server* server_api,BotId bot_id,PlayerId player_id,Key_t player_key,GameId game_id);
        void SetLastUpdate(miningbots::json::BotUpdate bot_update);
        miningbots::json::BotUpdate GetLastUpdate();
        std::string Move(Kilometer x,Kilometer y);
        std::string Scan(Kilometer x,Kilometer y);
        std::string Mine(Kilometer x,Kilometer y,ResourceId chunk_id,Kilogram amount);
        std::string Transfer(BotId target,Kilometer target_x,Kilometer target_y,ResourceId chunk_id,Kilogram amount);
        std::string BuildBot(miningbots::json::Variant variant=miningbots::json::Variant::kMiningBot);
        std::string Craft(int recipe_id);
        std::string Explode();
        // Run 3 market economy (factory bots only).
        std::string Buy(ResourceId resource_id,int quantity,int limit_price);
        std::string Sell(ResourceId resource_id,int quantity,int limit_price);
        std::string CancelOrder(Id order_id);
    };
}
#endif
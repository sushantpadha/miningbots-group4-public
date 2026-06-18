#include "base_types.h"
#include "climits"
#include "ctype.h"
#include "stdio.h"
#include "base_client/server_http_library.h"
#include "base_client/bot.h"
#include "base_client/player.h"
#include "client/connection.h"
#include "utils.h"
#include "json/arguments.h"
#include "json/action_build_bot.h"
#include "json/action_mine_request.h"
#include "json/action_move_request.h"
#include "json/action_scan_request.h"
#include "json/action_transfer_request.h"
#include "json/client_subscribe_request.h"
#include "json/error_response.h"
#include "json/game_status.h"
#include "json/get_games_response.h"
#include "json/join_game_request.h"
#include "json/join_game_response.h"
#include "json/map_config.h"
#include "json/trade_config.h"
#include "json/game_info.h"

#include "json/player_request.h"
#include "json/position.h"
#include "json/resource_config.h"

#include "spdlog/fmt/bundled/core.h"
#include "utils.h"
#include "json/server_config.h"
#include "json/player_config.h"
#include "json/update.h"
#include "json/player_update.h"
#include "json/variant.h"
#include "market.h"
#include "strategy.h"
#include <cpr/cpr.h>
#include <glaze/core/context.hpp>
#include <glaze/json/write.hpp>
#include <ixwebsocket/IXWebSocket.h>
#include <random>
#include <cmath>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <iostream>
#include <thread>
#include <unistd.h>

#include <boost/algorithm/string/trim.hpp>
#include <boost/algorithm/string/predicate.hpp>
#include <boost/asio/read_until.hpp>
#include <nlohmann/json.hpp>

std::default_random_engine rng{std::random_device{}()};
std::uniform_int_distribution<Id> id_generator{};

std::vector<Id> generate_player_keys(int n) {
  std::vector<Id> player_keys{};
  for (int i = 0; i < n; i++) {
    player_keys.push_back(id_generator(rng));
  }
  return player_keys;
}

void ThrowExceptionIfError(std::string_view response_text) {
  if (response_text.starts_with("{\"err")) {
    auto error_response =
        ReadJson<miningbots::json::ErrorResponse>(response_text);
    throw std::runtime_error(std::string{response_text});
  }
}

bool IsJobFinalized(const miningbots::json::JobStatus &job_status) {
  using namespace miningbots;
  return job_status == json::JobStatus::kCompleted ||
         job_status == json::JobStatus::kCancelledInsufficientEnergy ||
         job_status == json::JobStatus::kCancelled;
}

miningbots::json::BotUpdate* get_bot(BotId id, std::vector<miningbots::json::BotUpdate> bot_updates){
  for (miningbots::json::BotUpdate &bot_update:bot_updates){
    if(bot_update.id==id){
      return &bot_update;
    }
  }
  return nullptr;
}

// bot_list MUST be by reference: returning &bot into a by-value COPY dangled the
// instant this returned (the copy's destructor freed the Bot buffer), and the
// caller then wrote through it in SetLastUpdate — heap-use-after-free that crashed
// under multi-client load (AddressSanitizer-confirmed: free at return, write at the
// SetLastUpdate call site).
miningbots::client::Bot* get_bot_actor(BotId id, std::vector<miningbots::client::Bot> &bot_list){
  for(miningbots::client::Bot &bot:bot_list){
    if(bot.bot_id_==id){
      return &bot;
    }
  }
  return nullptr;
}

int main(int argc, char ** argv) {
  // please do not modify this code until I say below
  using namespace miningbots;

  // https://github.com/gabime/spdlog/wiki/3.-Custom-formatting
  spdlog::set_pattern("[%D %H:%M:%S.%F] [%^%l%$] [%s %!:%#] [%oms] [%ius]  %v");
  spdlog::set_level(spdlog::level::debug);
  // spdlog::cfg::load_env_levels();
  // Flush spdlog on every exit path so the last lines (kEndInWin/Loss/Draw)
  // make it to the log instead of being lost to async buffering.
  std::atexit([]() { spdlog::shutdown(); });

  // grab arguments
  miningbots::json::ArgumentsMap args;
  int sconf_count=0,pconf_count=0;
  bool double_config_allow=false;
  for (int i=0;i<argc;i++){
    if(boost::algorithm::starts_with(argv[i],"-")){
      std::string arg=std::string(argv[i]);
      if (boost::algorithm::starts_with(argv[i],"--player-key=")){
        std::string key=argv[i];
        key.erase(0,13);
        try {
          args.pkey=std::stoll(key.c_str());
        } catch(const std::exception& e) {
          SPDLOG_ERROR("Invalid format for player key: {}",key);
          std::exit(EXIT_FAILURE);
        }
      } else if(arg=="-kp"){
        i++;
        std::string key=argv[i];
        try {
          args.pkey=std::stoll(key.c_str());
        } catch(const std::exception& e) {
          SPDLOG_ERROR("Invalid format for player key: {}",key);
          std::exit(EXIT_FAILURE);
        }
      } else if (boost::algorithm::starts_with(argv[i],"--player-name=")){
        std::string name=argv[i];
        name.erase(0,14);
        args.pname=name;
      } else if(arg=="-np"){
        i++;
        std::string name=argv[i];
        args.pname=name;
      } else if (boost::algorithm::starts_with(argv[i],"--server-hostname=")){
        std::string hostname=argv[i];
        hostname.erase(0,18);
        args.shostname=hostname;
      } else if(arg=="-s"){
        i++;
        std::string hostname=argv[i];
        args.shostname=hostname;
      } else if (boost::algorithm::starts_with(argv[i],"--server-port=")){
        std::string port=argv[i];
        port.erase(0,14);
        try {
          args.sport=std::stoi(port);
        } catch(const std::exception& e) {
          SPDLOG_ERROR("Invalid format for server port: {}",port);
          std::exit(EXIT_FAILURE);
        }
      } else if(arg=="-p"){
        i++; // the value is found in the next argument
        std::string port=argv[i];
        try {
          args.sport=std::stoi(port);
        } catch(const std::exception& e) {
          SPDLOG_ERROR("Invalid format for server port: {}",port);
          std::exit(EXIT_FAILURE);
        }
      } else if (arg=="--enable-tls"){
        if(args.securityon==2)args.securityon=1;
        else {
          SPDLOG_ERROR("TLS enable/disable options double specified");
          std::exit(EXIT_FAILURE);
        }
      } else if (arg=="--disable-tls"){
        if(args.securityon==2)args.securityon=0;
        else {
          SPDLOG_ERROR("TLS enable/disable options double specified");
          std::exit(EXIT_FAILURE);
        }
      } else if (arg=="--allow-double-specify"){
        double_config_allow=true;
      } else if (boost::algorithm::starts_with(argv[i],"--server-config=")){
        std::string sconf=argv[i];
        sconf.erase(0,16);
        sconf_count++;
        if(double_config_allow){
          if(sconf_count==3){
            SPDLOG_ERROR("server_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        } else {
          if(sconf_count==2){
            SPDLOG_ERROR("server_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        args.sconf=sconf;
      } else if (arg=="-cs"){
        i++;
        std::string sconf=argv[i];
        sconf_count++;
        if(double_config_allow){
          if(sconf_count==3){
            SPDLOG_ERROR("server_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        } else {
          if(sconf_count==2){
            SPDLOG_ERROR("server_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        args.sconf=sconf;
      } else if (boost::algorithm::starts_with(argv[i],"--player-config=")){
        std::string pconf=argv[i];
        pconf.erase(0,16);
        pconf_count++;
        if(double_config_allow){
          if(pconf_count==3){
            SPDLOG_ERROR("player_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        } else {
          if(pconf_count==2){
            SPDLOG_ERROR("player_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        args.pconf=pconf;
      } else if (arg=="-cp") {
        i++;
        std::string pconf=argv[i];
        pconf_count++;
        if(double_config_allow){
          if(pconf_count==3){
            SPDLOG_ERROR("player_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        } else {
          if(pconf_count==2){
            SPDLOG_ERROR("player_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        args.pconf=pconf;
      } else if (arg=="--help" || arg=="-h"){
        std::system(fmt::format("less $(dirname {})/../help.txt",argv[0]).c_str());
        std::exit(EXIT_SUCCESS);
      } else if(arg=="--usage" || arg=="-hu"){
        std::system("xdg-open https://github.com/<FILL FORK USERNAME/REPONAME HERE> 1>/dev/null 2>/dev/null");
        std::exit(EXIT_SUCCESS);
      } else {
        SPDLOG_ERROR("Invalid argument: {}",argv[i]);
        std::exit(EXIT_FAILURE);
      }
    }
  }

  std::string json_str{};

  //fallback hostname and port if the JSON fails to load
  // std::string hostname = "server.bootcamp.tk.sg";
  // std::string hostname = "127.0.0.1";
  // std::string hostname = "15.206.189.28";
  std::string hostname = "localhost";
  int port = 9003;

  std::string config_path{"../config/"};
  // read the hostname and port from config file
  std::string server_config_path=config_path + "server_config.json";
  if(args.sconf!="!")server_config_path=args.sconf;
  auto str_buffer = ReadFile(server_config_path);
  auto server_config = ReadJson<miningbots::json::ServerConfig>(str_buffer);
  hostname = server_config.hostname;
  if(args.shostname!="-1")hostname=args.shostname;
  if(args.sport!=65536)server_config.port=args.sport;
  if(args.securityon==0 || args.securityon==1)server_config.security=args.securityon;
  if(server_config.port>0 && server_config.port<65536)port = server_config.port; // Accept configured port if in valid range (1-65535)
  bool security=server_config.security;
  std::string http_prot=security?"https":"http";
  miningbots::client::Server server_api(hostname,port,security);
  using namespace miningbots;
  struct UserData {
    GameId game_id;
    PlayerId player_id;
    bool HasSentMove = false;
    bool HasSentScan = false;
    bool HasSentMine = false;
    bool HasMovedBackToFactory = false;
    bool HasTransfered = false;
    bool HasBuiltBot = false;
    bool HasGottenPlayerName = false;
    json::Position factory_position;
    BotId factory_id;
    Microsecond time_point = TimeNow();
  };
  UserData user_data;

  miningbots::client::Player* player;
  std::vector<miningbots::client::Bot> bots;
  miningbots::client::Strategy* strategy_ptr = nullptr;
  // Steady-clock ms of the last ws Message — fed by the callback, watched by the
  // main-thread stall watchdog below.
  auto steady_ms = [] {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
  };
  std::atomic<long long> last_ws_ms{0};
  // ok you can modify anything below until I say so
  // TODO currently only works with one player. good enough
  ix::OnMessageCallback websocket_message_callback =
      ([&hostname, &port, &server_api, &player,&user_data,
        &bots, &strategy_ptr, &last_ws_ms, &steady_ms](const ix::WebSocketMessagePtr &message) {
        if (message->type == ix::WebSocketMessageType::Message) {
          last_ws_ms.store(steady_ms()); // feed the stall watchdog

          SPDLOG_INFO("       received ws:{}", message->str);
          if (message->str.starts_with("{\"err")) {
            auto error_response =
                ReadJson<miningbots::json::ErrorResponse>(message->str);
          } else if (message->str.starts_with("{\"upd")) {
            auto my_update = ReadJson<miningbots::json::Update>(message->str);
            using namespace miningbots;
            if(my_update.update_type==miningbots::json::UpdateType::kEndInDraw ||
               my_update.update_type==miningbots::json::UpdateType::kEndInWin ||
               my_update.update_type==miningbots::json::UpdateType::kEndInLoss)
               exit(EXIT_SUCCESS);
            if (!my_update.bot_updates.empty()) {
              for (miningbots::json::BotUpdate update:my_update.bot_updates){
                // do not change this section
                BotId id=update.id;
                auto bot=get_bot_actor(id,bots);
                if(bot!=nullptr){
                  bot->SetLastUpdate(update);
                }else{
                  miningbots::client::Bot bot(&server_api,id,my_update.player_id,player->player_key_,player->game_id_);
                  bots.push_back(bot);

                  if(update.variant==miningbots::json::Variant::kFactoryBot){
                    user_data.factory_id=id;
                  }
                }

                //change only below this line
              }
            }

            // Bots are now registered; run strategy on the full update.
            if (strategy_ptr != nullptr) {
              strategy_ptr->OnUpdate(my_update, bots);
            }
          }
        } else if (message->type == ix::WebSocketMessageType::Open) {
          SPDLOG_INFO("Connected {}:{}", hostname, port);
          // Re-send subscribe on every Open. This covers both the initial
          // connect and any silent reconnect ix-websocket performs after a
          // timeout / network blip — the server keeps no subscription state
          // across WS sessions, so a fresh socket starts unsubscribed and
          // would never receive tick updates until we re-announce ourselves.
          //
          // Do it OFF this callback thread: the Open message is delivered from
          // inside ix::WebSocket::connect(), so calling sendText() synchronously
          // here re-enters a half-initialised transport and segfaults (reliably
          // against a fast localhost server; masked by latency on a remote one).
          // A short delay lets connect() return before we send.
          if (player != nullptr) {
            std::thread([p = player]() {
              std::this_thread::sleep_for(std::chrono::milliseconds(50));
              p->Resubscribe();
            }).detach();
          }
        } else if (message->type == ix::WebSocketMessageType::Close) {
          // Don't exit — ix-websocket will auto-reconnect and the Open
          // handler above will re-subscribe. Logging only so we can see
          // disconnect/reconnect cycles in the log.
          SPDLOG_INFO("ws closed (auto-reconnect will follow)");
        } else if (message->type == ix::WebSocketMessageType::Error) {
          SPDLOG_WARN("ws error: {}", message->errorInfo.reason);
        } else if (message->type == ix::WebSocketMessageType::Ping ||
                   message->type == ix::WebSocketMessageType::Pong ||
                   message->type == ix::WebSocketMessageType::Fragment) {
          // no op
        }
      });

  //do not change anything below
  auto response_text = server_api.send_games_request();

  SPDLOG_INFO("{}", response_text);
  ThrowExceptionIfError(response_text);

  GameId game_id = 0;
  auto get_games_response = ReadJson<json::GetGamesResponse>(response_text);
  for (auto &g : get_games_response) {
    if (g.game_status == json::GameStatus::kNotStarted ||
        g.game_status == json::GameStatus::kOpen) {
      game_id = g.game_id;
      break;
    }
  }
  if (game_id == 0) {
    SPDLOG_ERROR("No open games found. {}", response_text);
    return 1;
  }
  SPDLOG_INFO("Found game id {}", game_id);

  response_text=server_api.send_map_config_request(glz::write_json(game_id));
  ThrowExceptionIfError(response_text);
  cpr::Response response;
  miningbots::json::MapConfig map_config=ReadJson<miningbots::json::MapConfig>(response_text);
  //SPDLOG_INFO("          map config for game {}: {}", game_id, response_text);

  // Run 3: load market rules. Tolerate a Run-2 server (no /trade_config) by
  // falling back to defaults (trading simply won't be used).
  miningbots::json::TradeConfig trade_config{};
  {
    std::string tc_text = server_api.send_trade_config_request();
    if (!tc_text.empty() && tc_text.find("market_") != std::string::npos) {
      // Tolerate unknown server keys (e.g. market_price_ratio) — raw glz::read_json
      // errors on them and silently leaves trade_config at its defaults
      // (market_price_max=100), which clamps every BuyLimit below the live ask.
      trade_config = ReadJson<miningbots::json::TradeConfig>(tc_text);
      SPDLOG_INFO("          trade_config loaded (max={}): {}",
                  trade_config.market_price_max, tc_text);
    } else {
      SPDLOG_INFO("          no /trade_config (Run 2 server) — trading disabled");
    }
  }

  std::string player_config_path=config_path + "player_config.json";
  SPDLOG_INFO(args.pconf);
  if(args.pconf!="!")player_config_path=args.pconf;
  str_buffer=ReadFile(player_config_path);
  miningbots::json::PlayerConfig player_config=ReadJson<miningbots::json::PlayerConfig>(str_buffer);
  if(args.pname!="!")player_config.player_name=args.pname;
  if(args.pkey!=ULLONG_MAX)player_config.player_key=args.pkey;
  Key_t player_key = player_config.player_key;
  std::string player_name=player_config.player_name;
  miningbots::client::Player player_obj(&server_api,game_id,player_key,player_name);
  player=&player_obj;
  // bigtrader: the market view is fed by the /trades ws (wired below). Built
  // unconditionally but only populated when BIGTRADER opens the trades socket.
  miningbots::client::Market market;
  miningbots::client::Strategy strategy_obj(&server_api, map_config, trade_config, &market);
  strategy_ptr = &strategy_obj;
  auto player_id_1=player->player_id_;
  SPDLOG_INFO("          Received player_id: {} for {}", player_id_1,
              player_name);

  printf("%p",player);
  // dont worry about this line. it creates the websocket connection. for some reason the connection can't be created in SubscribeWebSocket.
  DECLARE_PLAYER_CONNECTION(player_obj,server_api,websocket_message_callback);

  // bigtrader: open a SECOND websocket to /trades and feed the Market view.
  // Gated on BIGTRADER so default runs don't open a needless socket. The
  // subscribe payload is just {"game_id": <id>} (no player key — see ws_diag.py).
  std::unique_ptr<miningbots::client::Connection> trades_ws;
  static miningbots::client::Connection *trades_conn_ptr = nullptr;
  if (std::getenv("BIGTRADER") != nullptr) {
    std::string trades_sub = fmt::format("{{\"game_id\":{}}}", game_id);
    // The server sends a greeting first, then we subscribe (see trade_ui.py /
    // Market::Ingest). Replying off this thread via a short-delay detached
    // thread mirrors the /update socket: a synchronous send from inside the ws
    // callback re-enters a half-initialised transport and can crash.
    ix::OnMessageCallback trades_cb =
        ([&market, trades_sub](const ix::WebSocketMessagePtr &m) {
          if (m->type != ix::WebSocketMessageType::Message)
            return;
          if (market.Ingest(m->str) && trades_conn_ptr != nullptr) {
            std::thread([p = trades_conn_ptr, trades_sub]() {
              std::this_thread::sleep_for(std::chrono::milliseconds(50));
              p->sendWSText(trades_sub);
            }).detach();
          }
        });
    trades_ws = std::make_unique<miningbots::client::Connection>(
        server_config.security, hostname, port, "trades", trades_cb);
    trades_conn_ptr = trades_ws.get();
    // Subscribe from the MAIN thread now that the socket is open and the pointer
    // is set. The server's greeting fires the Message callback DURING the
    // blocking ctor (before trades_conn_ptr exists), so the greeting-triggered
    // subscribe in trades_cb misses the initial connect — this is the real send.
    // (The callback still resubscribes on later reconnects.)
    trades_ws->sendWSText(trades_sub);
    SPDLOG_INFO("bigtrader: /trades ws subscribed ({})", trades_sub);
  }

  // All the processing happens on the websocket callback thread; this main
  // thread just needs to stay alive. SLEEP rather than spin — a busy
  // `while(true){}` pins a whole CPU core at 100%, and with several clients
  // running it starves the very websocket threads doing the work (updates
  // arrive slower and slower until the client appears to hang).
  //
  // It also runs a STALL WATCHDOG. The server periodically goes silent — it
  // stops sending tick updates with no Close frame — so ix-websocket's
  // auto-reconnect never triggers and the bot sits idle for the rest of the
  // game. Updates normally arrive ~10+/s, so >kStallMs of silence (after the
  // first update has been seen) means the stream is dead: force a reconnect,
  // which re-subscribes and resumes the feed if the server is still alive.
  // 3 s, not 12 s: during the bigtrader trade phases (BUY_INPUTS/DUMP) the factory
  // issues only instant trades and the miners are idle, so NO bot has an active job
  // and the server streams nothing — the only thing that advances a tick is this
  // watchdog forcing a reconnect+snapshot. A 12 s interval made each trade-phase
  // step take 12 s (too slow to finish before the game ends); 3 s still sits well
  // above the normal ~10 updates/s cadence, so it won't false-trigger during play.
  const long long kStallMs = 3000;
  long long last_reconnect_ms = 0;
  while (true) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    long long last = last_ws_ms.load();
    if (last == 0)
      continue; // no update yet — still subscribing
    long long now = steady_ms();
    if (now - last > kStallMs && now - last_reconnect_ms > kStallMs) {
      SPDLOG_WARN("stall watchdog: no ws update for {}ms — reconnecting",
                  now - last);
      _player_websocket.Reconnect();
      last_reconnect_ms = now;
      last_ws_ms.store(now); // grace period before the next reconnect attempt
    }
  }
}

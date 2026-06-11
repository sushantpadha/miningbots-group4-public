#include "base_types.h"
#include "climits"
#include "ctype.h"
#include "stdio.h"
#include "base_client/server_http_library.h"
#include "base_client/bot.h"
#include "base_client/player.h"
#include "base_client/observer.h"
#include "base_client/game.h"
#include "client/connection.h"
#include "client/sudo.h"
#include "utils.h"
#include "json/arguments.h"
#include "json/action_build_bot.h"
#include "json/action_mine_request.h"
#include "json/action_move_request.h"
#include "json/action_scan_request.h"
#include "json/action_transfer_request.h"
#include "json/client_subscribe_request.h"
#include "json/create_map_request.h"
#include "json/error_response.h"
#include "json/game_status.h"
#include "json/get_games_response.h"
#include "json/join_game_request.h"
#include "json/join_game_response.h"
#include "json/map_config.h"
#include "json/observer_subscribe_request.h"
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
#include <cpr/cpr.h>
#include <glaze/core/context.hpp>
#include <glaze/json/write.hpp>
#include <ixwebsocket/IXWebSocket.h>
#include <random>
#include <cmath>
#include <spdlog/spdlog.h>
#include <stdexcept>
#include <iostream>
#include <unistd.h>
#include <csignal>

#include <boost/algorithm/string/trim.hpp>
#include <boost/algorithm/string/predicate.hpp>
#include <boost/algorithm/string/case_conv.hpp>
#include <boost/asio/read_until.hpp>

#include <readline/readline.h>
#include <readline/history.h>

#include <cstdlib>

#include<memory>

bool IsJobFinalized(const miningbots::json::JobStatus &job_status)
{
  using namespace miningbots;
  return job_status == json::JobStatus::kCompleted ||
         job_status == json::JobStatus::kCancelledInsufficientEnergy ||
         job_status == json::JobStatus::kCancelled;
}

std::shared_ptr<miningbots::client::Bot> get_bot_actor(BotId id, std::vector<std::shared_ptr<miningbots::client::Bot>> bot_list)
{
  for (std::shared_ptr<miningbots::client::Bot> bot : bot_list)
  {
    if (bot->bot_id_ == id)
    {
      return bot;
    }
  }
  return nullptr;
}

enum class MatchCommandResult
{
  MATCH_SUCCESS,
  FAIL_NO_MATCH,
  FAIL_SYNTAX_ERROR
};

MatchCommandResult CommandIs(std::string command, std::string str)
{
  bool match=boost::algorithm::starts_with(command, str);
  if (match)
    if(command[str.length()]==' ')return MatchCommandResult::MATCH_SUCCESS;
    else {
      SPDLOG_ERROR("Arguments expected after {}", str);
      return MatchCommandResult::FAIL_SYNTAX_ERROR;
    }
  else{
    return MatchCommandResult::FAIL_NO_MATCH;
  }
}

miningbots::json::ArgumentsMap GetProgramArguments(int argc,char** argv){
  miningbots::json::ArgumentsMap args;
  int sconf_count = 0, pconf_count = 0;
  bool double_config_allow = false;
  for (int i = 0; i < argc; i++)
  {
    if (boost::algorithm::starts_with(argv[i], "-"))
    {
      std::string arg = std::string(argv[i]);
      if (boost::algorithm::starts_with(arg, "--player-key="))
      {
        std::string key = arg;
        key.erase(0, 13);
        try
        {
          args.pkey = std::stoll(key.c_str());
        }
        catch (const std::exception &e)
        {
          SPDLOG_ERROR("Invalid format for player key: {}", key);
          std::exit(EXIT_FAILURE);
        }
      }
      else if (arg == "--player-key" || arg == "-kp")
      {
        i++;
        if (i >= argc || boost::algorithm::starts_with(argv[i], "-"))
        {
          SPDLOG_ERROR("Missing value for player key");
          std::exit(EXIT_FAILURE);
        }
        std::string key = argv[i];
        try
        {
          args.pkey = std::stoll(key.c_str());
        }
        catch (const std::exception &e)
        {
          SPDLOG_ERROR("Invalid format for player key: {}", key);
          std::exit(EXIT_FAILURE);
        }
      }
      else if (boost::algorithm::starts_with(arg, "--observer-key="))
      {
        std::string key = arg;
        key.erase(0, 15);
        try
        {
          args.okey = std::stoll(key.c_str());
        }
        catch (const std::exception &e)
        {
          SPDLOG_ERROR("Invalid format for observer key: {}", key);
          std::exit(EXIT_FAILURE);
        }
      }
      else if (arg == "-ko")
      {
        i++;
        if (i >= argc || boost::algorithm::starts_with(argv[i], "-"))
        {
          SPDLOG_ERROR("Missing value for observer key");
          std::exit(EXIT_FAILURE);
        }
        std::string key = argv[i];
        try
        {
          args.okey = std::stoll(key.c_str());
        }
        catch (const std::exception &e)
        {
          SPDLOG_ERROR("Invalid format for observer key: {}", key);
          std::exit(EXIT_FAILURE);
        }
      }
      else if (boost::algorithm::starts_with(arg, "--player-name="))
      {
        std::string name = arg;
        name.erase(0, 14);
        args.pname = name;
      }
      else if (arg == "-np" || arg == "--player-name")
      {
        i++;
        if (i >= argc || boost::algorithm::starts_with(argv[i], "-"))
        {
          SPDLOG_ERROR("Missing value for player name");
          std::exit(EXIT_FAILURE);
        }
        std::string name = argv[i];
        args.pname = name;
      }
      else if (boost::algorithm::starts_with(arg, "--observer-name="))
      {
        std::string name = arg;
        name.erase(0, 16);
        args.oname = name;
      }
      else if (arg == "-no" || arg == "--observer-name")
      {
        i++;
        if (i >= argc || boost::algorithm::starts_with(argv[i], "-"))
        {
          SPDLOG_ERROR("Missing value for observer name");
          std::exit(EXIT_FAILURE);
        }
        std::string name = argv[i];
        args.oname = name;
      }
      else if (boost::algorithm::starts_with(arg, "--server-hostname="))
      {
        std::string hostname = arg;
        hostname.erase(0, 18);
        args.shostname = hostname;
      }
      else if (arg == "--server-hostname" || arg == "-s")
      {
        i++;
        if (i >= argc || boost::algorithm::starts_with(argv[i], "-"))
        {
          SPDLOG_ERROR("Missing value for server hostname");
          std::exit(EXIT_FAILURE);
        }
        std::string hostname = argv[i];
        args.shostname = hostname;
      }
      else if (boost::algorithm::starts_with(arg, "--server-port="))
      {
        std::string port = arg;
        port.erase(0, 14);
        try
        {
          args.sport = std::stoi(port);
        }
        catch (const std::exception &e)
        {
          SPDLOG_ERROR("Invalid format for server port: {}", port);
          std::exit(EXIT_FAILURE);
        }
      }
      else if (arg == "--server-port" || arg == "-p")
      {
        i++; // the value is found in the next argument
        if (i >= argc || boost::algorithm::starts_with(argv[i], "-"))
        {
          SPDLOG_ERROR("Missing value for server port");
          std::exit(EXIT_FAILURE);
        }
        std::string port = argv[i];
        try
        {
          args.sport = std::stoi(port);
        }
        catch (const std::exception &e)
        {
          SPDLOG_ERROR("Invalid format for server port: {}", port);
          std::exit(EXIT_FAILURE);
        }
      }
      else if (arg == "--enable-tls")
      {
        if (args.securityon == 2)
          args.securityon = 1;
        else
        {
          SPDLOG_ERROR("TLS enable/disable options double specified");
          std::exit(EXIT_FAILURE);
        }
      }
      else if (arg == "--disable-tls")
      {
        if (args.securityon == 2)
          args.securityon = 0;
        else
        {
          SPDLOG_ERROR("TLS enable/disable options double specified");
          std::exit(EXIT_FAILURE);
        }
      }
      else if (arg == "--allow-double-specify")
      {
        double_config_allow = true;
      }
      else if (boost::algorithm::starts_with(arg, "--server-config="))
      {
        std::string sconf = arg;
        sconf.erase(0, 16);
        sconf_count++;
        if (double_config_allow)
        {
          if (sconf_count == 3)
          {
            SPDLOG_ERROR("server_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        else
        {
          if (sconf_count == 2)
          {
            SPDLOG_ERROR("server_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        args.sconf = sconf;
      }
      else if (arg == "--server-config" || arg == "-cs")
      {
        i++;
        if (i >= argc || boost::algorithm::starts_with(argv[i], "-"))
        {
          SPDLOG_ERROR("Missing value for server config");
          std::exit(EXIT_FAILURE);
        }
        std::string sconf = argv[i];
        sconf_count++;
        if (double_config_allow)
        {
          if (sconf_count == 3)
          {
            SPDLOG_ERROR("server_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        else
        {
          if (sconf_count == 2)
          {
            SPDLOG_ERROR("server_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        args.sconf = sconf;
      }
      else if (boost::algorithm::starts_with(arg, "--player-config="))
      {
        std::string pconf = arg;
        pconf.erase(0, 16);
        pconf_count++;
        if (double_config_allow)
        {
          if (pconf_count == 3)
          {
            SPDLOG_ERROR("player_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        else
        {
          if (pconf_count == 2)
          {
            SPDLOG_ERROR("player_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        args.pconf = pconf;
      }
      else if (arg == "--player-config" || arg == "-cp")
      {
        i++;
        if (i >= argc || boost::algorithm::starts_with(argv[i], "-"))
        {
          SPDLOG_ERROR("Missing value for player config");
          std::exit(EXIT_FAILURE);
        }
        std::string pconf = argv[i];
        pconf_count++;
        if (double_config_allow)
        {
          if (pconf_count == 3)
          {
            SPDLOG_ERROR("player_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        else
        {
          if (pconf_count == 2)
          {
            SPDLOG_ERROR("player_config.json path double specified");
            std::exit(EXIT_FAILURE);
          }
        }
        args.pconf = pconf;
      }
      else if (arg == "--help" || arg == "-h")
      {
        std::system(fmt::format("less $(dirname {})/../help.txt", argv[0]).c_str());
        std::exit(EXIT_SUCCESS);
      }
      else if (arg == "--usage" || arg == "-hu")
      {
        std::system("xdg-open https://github.com/danielh13210/miningbots-console-client 1>/dev/null 2>/dev/null");
        std::exit(EXIT_SUCCESS);
      }
      else
      {
        SPDLOG_ERROR("Invalid argument: {}", argv[i]);
        std::exit(EXIT_FAILURE);
      }
    }
  }
  return args;
}

// HACK: add custom stoui function to std ( to help prevent out of range values)
// https://stackoverflow.com/a/8715855
namespace std
{
  unsigned int stoui(std::string const &str, size_t *idx = 0, int base = 10)
  {
    unsigned long result = std::stoul(str, idx, base);
    if (result > std::numeric_limits<unsigned>::max())
    {
      throw std::out_of_range("stoui");
    }
    return result;
  }
}

std::string GetPrompt(int sudo_mode){
  std::string prompt;
  if (sudo_mode == 1)
    prompt+="(sudo) ";
  prompt+="miningbots-client>";
  return prompt;
}

sig_atomic_t sigint_received=false;
void handle_sigint(int sig) {
    (void)sig;
    sigint_received=true;
}

int event_hook() {
    if (sigint_received) {
        rl_replace_line("", 0);
        std::cout<<"\n";
        rl_point = 0;
        rl_on_new_line();
        rl_redisplay();
        sigint_received = false;
    }
    return 0;
}

int main(int argc, char **argv)
{
  using namespace miningbots;

  // https://github.com/gabime/spdlog/wiki/3.-Custom-formatting
  spdlog::set_pattern("[%D %H:%M:%S.%F] [%^%l%$] [%s %!:%#] [%oms] [%ius]  %v");
  spdlog::set_level(spdlog::level::debug);
  // spdlog::cfg::load_env_levels();

  // grab arguments
  miningbots::json::ArgumentsMap args=GetProgramArguments(argc,argv);

  // fallback hostname and port if the JSON fails to load
  //  std::string hostname = "server.bootcamp.tk.sg";
  //  std::string hostname = "127.0.0.1";
  //  std::string hostname = "15.206.189.28";
  std::string hostname = "localhost";
  int port = 9003;

  std::string config_path{"../config/"};
  // read the hostname and port from config file
  std::string server_config_path = config_path + "server_config.json";
  if (args.sconf != "!")
    server_config_path = args.sconf;
  auto str_buffer = ReadFile(server_config_path);
  auto server_config = ReadJson<miningbots::json::ServerConfig>(str_buffer);
  hostname = server_config.hostname;
  if (args.shostname != "-1")
    hostname = args.shostname;
  if (args.sport != 65536)
    server_config.port = args.sport;
  if (args.securityon == 0 || args.securityon == 1)
    server_config.security = args.securityon;
  if (server_config.port > 0 && server_config.port < 65536)
    port = server_config.port; // Accept configured port if in valid range (1-65535)
  bool security = server_config.security;
  std::string http_prot = security ? "https" : "http";
  miningbots::client::Server server_api(hostname, port, security);
  struct UserData
  {
    GameId game_id;
    PlayerId player_id;
  };

  miningbots::client::Player *player;
  std::vector<std::shared_ptr<miningbots::client::Bot>> bots;
  Microsecond last_checkpoint_time = TimeNow();
  #define CHECKPOINT_TIMEOUT_USEC 300000
  //wait until a checkpoint (kTickUpdate) appears(TimeNow()-last_checkpoint_time<=CHECKPOINT_TIMEOUT_USEC)
  // when a new checkpoint arrives, the difference should be small
  // when checkpoints stop, the difference will grow
  #define WAIT_TILL_CHECKPOINT() while(TimeNow()-last_checkpoint_time>CHECKPOINT_TIMEOUT_USEC)usleep(10000);\
                                while(TimeNow()-last_checkpoint_time<CHECKPOINT_TIMEOUT_USEC)usleep(10000);

  bool exiting = false;
  // TODO currently only works with one player. good enough
  ix::OnMessageCallback websocket_message_callback =
      ([&hostname, &port, &server_api, &player,
        &bots, &last_checkpoint_time, &exiting](const ix::WebSocketMessagePtr &message)
       {
        if (message->type == ix::WebSocketMessageType::Message) {

          SPDLOG_INFO("       received ws:{}", message->str);
          last_checkpoint_time = TimeNow();
          if (message->str.starts_with("{\"err")) {
            auto error_response =
                ReadJson<miningbots::json::ErrorResponse>(message->str);
          } else if (message->str.starts_with("{\"upd")) {
            auto my_update = ReadJson<miningbots::json::Update>(message->str);
            if((my_update.update_type==miningbots::json::UpdateType::kEndInDraw ||
               my_update.update_type==miningbots::json::UpdateType::kEndInWin ||
               my_update.update_type==miningbots::json::UpdateType::kEndInLoss) && !exiting)
               exit(EXIT_SUCCESS);
            if (!my_update.bot_updates.empty()) {
              for (miningbots::json::BotUpdate update:my_update.bot_updates){
                BotId id=update.id;
                auto bot=get_bot_actor(id,bots);
                if(bot!=nullptr){
                  bot->SetLastUpdate(update);
                }else{
                  std::shared_ptr<miningbots::client::Bot> bot=player->_FederateBot(id);
                  bot->SetLastUpdate(update);
                  bots.push_back(bot);
                }
              }
            }

          } else if (message->type == ix::WebSocketMessageType::Fragment) {
            // no op
          } else if (message->type == ix::WebSocketMessageType::Error) {
            // no op
          } else if (message->type == ix::WebSocketMessageType::Open) {
            SPDLOG_INFO("Connected {}:{}", hostname, port);
          } else if (message->type == ix::WebSocketMessageType::Close) {
            SPDLOG_INFO("received close");
            std::exit(EXIT_SUCCESS);
          } else if (message->type == ix::WebSocketMessageType::Ping) {
            // no op
          } else if (message->type == ix::WebSocketMessageType::Pong) {
            // no op
          }
        } });

  ix::OnMessageCallback observer_ws_message_callback =
      ([&hostname, &port](const ix::WebSocketMessagePtr &message)
       {
        if (message->type == ix::WebSocketMessageType::Message) {
          // SPDLOG_INFO("       received observer:{}", message->str);
        } else if (message->type == ix::WebSocketMessageType::Fragment) {
          // no op
        } else if (message->type == ix::WebSocketMessageType::Error) {
          auto error_message = fmt::format(
              "Error: {}\nretries: {}\nWait time(ms): {}\nHTTP Status: {}",
              message->errorInfo.reason, message->errorInfo.retries,
              message->errorInfo.wait_time, message->errorInfo.http_status);
          SPDLOG_ERROR(error_message);
        } else if (message->type == ix::WebSocketMessageType::Open) {
          SPDLOG_INFO("observer connected {}:{}", hostname, port);
        } else if (message->type == ix::WebSocketMessageType::Close) {
          SPDLOG_INFO("observer closed");
          std::exit(EXIT_SUCCESS);
        } else if (message->type == ix::WebSocketMessageType::Ping) {
          // no op
        } else if (message->type == ix::WebSocketMessageType::Pong) {
          // no op
        } });

  std::string response_text;
  auto get_games_response = server_api.GetGamesList(&response_text);
  SPDLOG_INFO("Game info: {}", response_text);

  GameId game_id = 0;
  std::unique_ptr<miningbots::client::Game> game;
  for (auto &g : get_games_response)
  {
    if (g.game_status == json::GameStatus::kNotStarted ||
        g.game_status == json::GameStatus::kOpen)
    {
      game_id = g.game_id;
      game=std::make_unique<miningbots::client::Game>(&server_api, game_id);
      break;
    }
  }
  if (game_id == 0)
  {
    SPDLOG_ERROR("No open games found. {}", response_text);
    return 1;
  }
  SPDLOG_INFO("Found game id {}", game_id);

  json::CreateMapRequest create_map_request{10,
                                            10,
                                            {{1, 1}},
                                            {{"          "},
                                             {"          "},
                                             {"          "},
                                             {"          "},
                                             {"          "},
                                             {"          "},
                                             {"          "},
                                             {"   XX     "},
                                             {"          "},
                                             {"          "}}};
  // // response = cpr::Post(
  // //     cpr::Url{fmt::format("http://{}:{}/restart_game", hostname, port)},
  // //     cpr::Header{{"Content-Type", "application/json"}},
  // //     cpr::Parameters{
  // //         {"game_id", glz::write_json(game_id)},
  // //         // {"create_map_request", glz::write_json(create_map_request)}
  // //     });

  // game_id = 0;

  // response =
  //     cpr::Get(cpr::Url{fmt::format("http://{}:{}/games", hostname, port)});

  // SPDLOG_INFO("{}", response.text);
  // ThrowExceptionIfError(response.text);

  // std::this_thread::sleep_for(std::chrono::milliseconds(200));
  // get_games_response = ReadJson<json::GetGamesResponse>(response.text);
  // for (auto &g : get_games_response) {
  //   if (g.game_status == json::GameStatus::kNotStarted ||
  //       g.game_status == json::GameStatus::kOpen) {
  //     game_id = g.game_id;
  //     break;
  //   }
  // }
  // if (game_id == 0) {
  //   SPDLOG_ERROR("No open games found. {}", response.text);
  //   return 1;
  // }
  // SPDLOG_INFO("Found game id {}", game_id);

  miningbots::json::MapConfig map_config = game->GetMapConfig();
  // SPDLOG_INFO("          map config for game {}: {}", game_id, response_text);

  std::string player_config_path = config_path + "player_config.json";
  SPDLOG_INFO(args.pconf);
  if (args.pconf != "!")
    player_config_path = args.pconf;
  str_buffer = ReadFile(player_config_path);
  miningbots::json::PlayerConfig player_config = ReadJson<miningbots::json::PlayerConfig>(str_buffer);
  if (args.pname != "!")
    player_config.player_name = args.pname;
  if (args.oname != "!")
    player_config.observer_name = args.oname;
  if (args.pkey != ULLONG_MAX)
    player_config.player_key = args.pkey;
  if (args.okey != ULLONG_MAX)
    player_config.observer_key = args.okey;
  Key_t player_key = player_config.player_key;
  Key_t observer_key = player_config.observer_key;
  std::string player_name = player_config.player_name;
  std::string observer_name = player_config.observer_name;
  miningbots::client::Player player_obj(&server_api, game_id, player_key, player_name,websocket_message_callback);
  miningbots::client::Observer observer(&server_api, game_id, observer_key, observer_name,observer_ws_message_callback);
  player = &player_obj;
  // enable them
  player_obj.Start();
  observer.Start();
  auto player_id_1 = player->player_id_;
  SPDLOG_INFO("          Received player_id: {} for {}", player_id_1,
              player_name);

  printf("%p", player);

  // CTRL+C to clear command
  std::signal(SIGINT, handle_sigint);

  #define match_command(cmd) if(CommandIs(command,cmd)==MatchCommandResult::FAIL_SYNTAX_ERROR) continue; else if(CommandIs(command,cmd)==MatchCommandResult::MATCH_SUCCESS)
  rl_event_hook=event_hook;

  std::shared_ptr<miningbots::client::Bot> bot;
  while (true)
  {
    std::string prompt = GetPrompt(sudo::sudo_mode);
    std::string command;
    char* rl_line = readline(prompt.c_str());
    if (rl_line==nullptr){
      exit(EXIT_SUCCESS);
    }
    command = boost::algorithm::trim_copy(std::string(rl_line));
    if (command.length() == 0)
      continue;

    if (command == "exit" ||
        command == "quit" ||
        command == "exit force" ||
        command == "quit force")
    {
      if (sudo::sudo_mode == 1)
      {
        command.erase(0, 4);
        if (!boost::algorithm::starts_with(command, " force"))
        {
          sudo::set_sudo_mode(0);
          continue;
        }
      }
      SPDLOG_INFO("Exit command sent, exiting");
      exit(EXIT_SUCCESS);
    }
    else match_command("bot_id")
    {
      command.erase(0, 7);
      BotId bot_id;
      try
      {
        bot_id = std::stoui(command);
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid format for bot_id");
        continue;
      }
      auto bot_in = get_bot_actor(bot_id, bots);
      if (!bot_in)
      {
        SPDLOG_ERROR("Bot {} not found", bot_id);
        continue;
      }
      bot = bot_in;
      SPDLOG_INFO("Set bot ID: {}", bot_id);
    }
    else match_command("move")
    {
      command.erase(0, 5);
      Kilometer target_x;
      try
      {
        target_x = std::stoui(command.c_str());
        if (target_x < 0 || target_x >= map_config.max_x)
        {
          SPDLOG_ERROR("Invalid x coordinate");
          continue;
        }
      }
      catch (const std::out_of_range &e)
      {
        SPDLOG_ERROR("Invalid x coordinate");
        continue;
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid x coordinate format");
        continue;
      }
      command.erase(0, target_x > 0 ? (int)log10((double)target_x) + 1 : 1);
      if (command[0] != ' ')
      {
        SPDLOG_ERROR("Syntax error: space character must follow X");
        continue;
      }
      command.erase(0, 1); // remove space character
      Kilometer target_y;
      try
      {
        target_y = std::stoui(command.c_str());
        if (target_y < 0 || target_y >= map_config.max_y)
        {
          SPDLOG_ERROR("Invalid y coordinate");
          continue;
        }
      }
      catch (const std::out_of_range &e)
      {
        SPDLOG_ERROR("Invalid y coordinate");
        continue;
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid y coordinate format");
        continue;
      }
      if (bot == nullptr)
      {
        SPDLOG_ERROR("Bot ID not set. Use bot_id <BOT ID> to set.");
        continue;
      }
      std::string response_str = bot->Move(target_x, target_y);
      if (boost::algorithm::starts_with(response_str, "{\"err"))
      {
        SPDLOG_ERROR(response_str);
        continue; // quit if exception occurs
      }
      else
      {
        SPDLOG_INFO(response_str);
        WAIT_TILL_CHECKPOINT();
      }
    }
    else match_command("scan")
    {
      command.erase(0, 4);
      if (command[0] != ' ')
      {
        SPDLOG_ERROR("Syntax error: space character must follow scan command");
        continue;
      }
      command.erase(0, 1); // remove space character

      Kilometer target_x;
      try
      {
        target_x = std::stoui(command.c_str());
        if (target_x < 0 || target_x >= map_config.max_x)
        {
          SPDLOG_ERROR("Invalid x coordinate");
          continue;
        }
      }
      catch (const std::out_of_range &e)
      {
        SPDLOG_ERROR("Invalid x coordinate");
        continue;
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid x coordinate format");
        continue;
      }
      command.erase(0, target_x > 0 ? (int)log10((double)target_x) + 1 : 1);
      if (command[0] != ' ')
      {
        SPDLOG_ERROR("Syntax error: space character must follow X");
        continue;
      }
      command.erase(0, 1); // remove space character
      Kilometer target_y;
      try
      {
        target_y = std::stoui(command.c_str());
        if (target_y < 0 || target_y >= map_config.max_y)
        {
          SPDLOG_ERROR("Invalid y coordinate");
          continue;
        }
      }
      catch (const std::out_of_range &e)
      {
        SPDLOG_ERROR("Invalid y coordinate");
        continue;
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid y coordinate format");
        continue;
      }
      if (bot == nullptr)
      {
        SPDLOG_ERROR("Bot ID not set. Use bot_id <BOT ID> to set.");
        continue;
      }
      response_text = bot->Scan(target_x, target_y);
      if (boost::algorithm::starts_with(response_text, "{\"err"))
      {
        SPDLOG_ERROR(response_text);
        continue; // quit if exception occurs
      }
      else
      {
        SPDLOG_INFO(response_text);
        WAIT_TILL_CHECKPOINT();
      }
    }
    else match_command("show")
    {
      command.erase(0, 5);
      std::istringstream object_stream(command); // get the first word of the command and ignore everything else
      std::string object;
      object_stream >> object;
      if (object == "map_config")
      {
        std::cout << "Map config:\n"
                  << PrettyPrintJson(glz::write_json(map_config)) << "\n";
      }
      else if (object == "game")
      {
        std::string id_str;
        object_stream >> id_str;
        if (id_str.length() == 0)
        {
          SPDLOG_ERROR("Game ID unspecified");
          continue;
        }
        std::string response_text;
        std::vector<miningbots::json::GameUpdate> all_games = server_api.GetGamesList(&response_text);
        if (id_str == "all")
        {
          if (sudo::sudo_mode == 0)
          {
            SPDLOG_ERROR("Sudo mode is required");
            continue;
          }
          std::cout << "all games:\n"
                    << PrettyPrintJson(response_text) << "\n";
          continue; // prevent fall through to finding code
        }
        bool found = false;
        GameId id;
        for (auto game_info : all_games)
        {
          if (id_str == "current")
            id = game_id;
          else
          {
            if (sudo::sudo_mode == 0 && game_id != std::stoui(id_str.c_str()))
            {
              SPDLOG_ERROR("Sudo mode is required");
              found = true; // Prevent showing the game not found error
              break;
            }
            try
            {
              id = std::stoui(id_str.c_str());
            }
            catch (const std::out_of_range &e)
            {
              SPDLOG_WARN("Could not find game {}", id_str);
              found = true;
              break;
            }
            catch (const std::exception &e)
            {
              SPDLOG_ERROR("Invalid game ID format");
              found = true; // skip error code
              break;
            }
          }
          if (game_info.game_id == id)
          {
            found = true;
            std::cout << id_str << " game info:\n"
                      << PrettyPrintJson(glz::write_json(game_info)) << "\n";
          }
        }
        if (!found)
        {
          SPDLOG_WARN("Could not find game {}", (int)id);
        }
      }
      else if (object == "bot")
      {
        std::string bot_id_view_str;
        BotId bot_id_view;
        object_stream >> bot_id_view_str;
        // grab the bot updates
        std::vector<miningbots::json::BotUpdate> bot_updates;
        for (std::shared_ptr<miningbots::client::Bot> bot : bots)
        {
          bot_updates.push_back(bot->GetLastUpdate());
        }
        if (bot_id_view_str == "all")
        {
          std::cout << "All bots:\n"
                    << PrettyPrintJson(glz::write_json(bot_updates)) << "\n";
          continue;
        }
        if (bot_id_view_str == "active")
        {
          if (bot == nullptr)
          {
            SPDLOG_ERROR("Bot ID not set. Use bot_id <BOT_ID> to set.");
            continue;
          }
          bot_id_view = bot->bot_id_;
        }
        else
        {
          try
          {
            bot_id_view = std::stoui(bot_id_view_str.c_str());
          }
          catch (const std::out_of_range &e)
          {
            SPDLOG_WARN("Bot ID {} not found", bot_id_view_str);
            continue;
          }
          catch (const std::exception &e)
          {
            SPDLOG_ERROR("Invalid bot ID format");
            continue;
          }
        }
        bool found = false;
        for (miningbots::json::BotUpdate bot : bot_updates)
        {
          if (bot.id == bot_id_view)
          {
            if (bot_id_view_str == "active")
              std::cout << "Active bot info:\n";
            else
              std::cout << "Bot " << bot_id_view_str << ":\n";
            std::cout << PrettyPrintJson(glz::write_json(bot)) << "\n";
            found = true;
          }
        }
        if (!found)
        {
          SPDLOG_WARN("Bot ID {} was not found", bot_id_view);
        }
      }
      else if (object == "player")
      {
        std::string player_id_view_str;
        object_stream >> player_id_view_str;
        PlayerId player_id_view;
        if (player_id_view_str == "current")
          player_id_view = player_id_1;
        else
        {
          try
          {
            player_id_view = std::stoui(player_id_view_str.c_str());
          }
          catch (const std::out_of_range &e)
          {
            SPDLOG_WARN("Player {} not found", player_id_view_str);
            continue;
          }
          catch (const std::exception &e)
          {
            SPDLOG_ERROR("Invalid player ID format");
            continue;
          }
        }
        miningbots::json::PlayerUpdate player_info;
        try
        {
          player_info = game->GetPlayerInfo(player_id_view);
        }
        catch (const std::runtime_error &e)
        {
          if (std::string(e.what()) == "Player not found")
          {
            SPDLOG_WARN("Player {} not found", player_id_view);
            continue;
          }
          else
          {
            throw e; // rethrow other exceptions
          }
        }
        std::cout << player_id_view << " player info:\n"
                  << PrettyPrintJson(glz::write_json(player_info)) << "\n";
      }
      else
      {
        SPDLOG_ERROR("Invalid object to display: {}", object);
      }
    }
    else match_command("mine")
    {
      command.erase(0, 5);
      Kilometer target_x;
      try
      {
        target_x = std::stoui(command.c_str());
        if (target_x < 0 || target_x >= map_config.max_x)
        {
          SPDLOG_ERROR("Invalid X coordinate");
          continue;
        }
      }
      catch (const std::out_of_range &e)
      {
        SPDLOG_ERROR("Invalid X coordinate");
        continue;
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid X coordinate format");
        continue;
      }
      command.erase(0, target_x > 0 ? (int)log10((double)target_x) + 1 : 1);
      if (command[0] != ' ')
      {
        SPDLOG_ERROR("Syntax error: space character must follow X");
        continue;
      }
      command.erase(0, 1); // remove space character
      Kilometer target_y;
      try
      {
        target_y = std::stoui(command.c_str());
        if (target_y < 0 || target_y >= map_config.max_y)
        {
          SPDLOG_ERROR("Invalid Y coordinate");
          continue;
        }
      }
      catch (const std::out_of_range &e)
      {
        SPDLOG_ERROR("Invalid Y coordinate");
        continue;
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid Y coordinate format");
        continue;
      }
      // Find digits in integer: https://stackoverflow.com/a/1489928
      command.erase(0, target_y > 0 ? (int)log10((double)target_y) + 1 : 1);
      if (command[0] != ' ')
      {
        SPDLOG_ERROR("Syntax error: space character must follow Y coordinate");
        continue;
      }
      command.erase(0, 1); // remove space character
      ResourceId resource_id=9999; //sentinel value for error
      std::string* resource=nullptr;
      try
      {
        resource_id = std::stoui(command.c_str());
      }
      catch (const std::exception &e)
      {
        std::string resource_name=GetTillSpace(command);
        resource=&resource_name;
        for(unsigned int i=0;i<map_config.resource_configs.size();i++){
          if(boost::algorithm::to_lower_copy(map_config.resource_configs[i].name)==boost::algorithm::to_lower_copy(resource_name)){
            resource_id=i;
            break;
          }
        }
        if(resource_id==9999){
          SPDLOG_ERROR("Invalid resource_id format or name not found");
          continue;
        }
      }
      // Find digits in integer: https://stackoverflow.com/a/1489928
      if(resource==nullptr)command.erase(0, resource_id > 0 ? (int)log10((double)resource_id) + 1 : 1);
      else command.erase(0, resource->length());
      if (command[0] != ' ')
      {
        SPDLOG_ERROR("Syntax error: space character must follow resource ID");
        continue;
      }
      command.erase(0, 1); // remove space character
      Kilogram amount;
      try
      {
        amount = std::stoui(command.c_str());
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid format for amount");
        continue;
      }
      try
      {
        amount = std::stoui(command.c_str());
      }
      catch (std::exception &e)
      {
        SPDLOG_ERROR("Invalid format for amount");
        continue;
      }
      if (bot == nullptr)
      {
        SPDLOG_ERROR("Bot ID not set. Use bot_id <BOT ID> to set.");
        continue;
      }
      response_text = bot->Mine(target_x, target_y, resource_id, amount);
      if (boost::algorithm::starts_with(response_text, "{\"err"))
      {
        SPDLOG_ERROR(response_text);
        continue; // quit if exception occurs
      }
      else
      {
        SPDLOG_INFO(response_text);
        WAIT_TILL_CHECKPOINT();
      }
    }
    else match_command("build_bot")
    {
      if (bot == nullptr)
      {
        SPDLOG_ERROR("Bot ID not set. Use bot_id <BOT ID> to set.");
        continue;
      }
      command.erase(0,sizeof("build_bot")-1);
      if (!command.empty() && command.at(0) != ' ') SPDLOG_ERROR("Arguments required after build_bot");
      command.erase(0,1);
      miningbots::json::Variant type=(miningbots::json::Variant)std::stoui(command);
      response_text = bot->BuildBot(type);
      if (boost::algorithm::starts_with(response_text, "{\"err"))
      {
        SPDLOG_ERROR(response_text);
        continue; // quit if exception occurs
      }
      else
      {
        SPDLOG_INFO(response_text);
        WAIT_TILL_CHECKPOINT();
      }
    }
    else match_command("transfer")
    {
      command.erase(0, 9);
      BotId target_id;
      try
      {
        target_id = std::stoui(command.c_str());
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid format for target_id");
        continue;
      }
      command.erase(0, target_id > 0 ? (int)log10((double)target_id) + 1 : 1);
      if (command[0] != ' ')
      {
        SPDLOG_ERROR("Syntax error: space character must follow bot ID");
        continue;
      }
      command.erase(0, 1); // remove space character
      Kilometer target_x;
      try
      {
        target_x = std::stoui(command.c_str());
        if (target_x < 0 || target_x >= map_config.max_x)
        {
          SPDLOG_ERROR("Invalid x coordinate");
          continue;
        }
      }
      catch (const std::out_of_range &e)
      {
        SPDLOG_ERROR("Invalid x coordinate");
        continue;
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid x coordinate format");
        continue;
      }
      command.erase(0, target_x > 0 ? (int)log10((double)target_x) + 1 : 1);
      if (command[0] != ' ')
      {
        SPDLOG_ERROR("Syntax error: space character must follow X");
        continue;
      }
      command.erase(0, 1); // remove space character
      Kilometer target_y;
      try
      {
        target_y = std::stoui(command.c_str());
        if (target_y < 0 || target_y >= map_config.max_y)
        {
          SPDLOG_ERROR("Invalid y coordinate");
          continue;
        }
      }
      catch (const std::out_of_range &e)
      {
        SPDLOG_ERROR("Invalid y coordinate");
        continue;
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid y coordinate format");
        continue;
      }
      // Find digits in integer: https://stackoverflow.com/a/1489928
      command.erase(0, target_y > 0 ? (int)log10((double)target_y) + 1 : 1);
      if (command[0] != ' ')
      {
        SPDLOG_ERROR("Syntax error: space character must follow Y");
        continue;
      }
      command.erase(0, 1); // remove space character
      ResourceId resource_id=9999; //sentinel value for error
      std::string* resource=nullptr;
      try
      {
        resource_id = std::stoui(command.c_str());
      }
      catch (const std::exception &e)
      {
        std::string resource_name=GetTillSpace(command);
        resource=&resource_name;
        for(unsigned int i=0;i<map_config.resource_configs.size();i++){
          if(boost::algorithm::to_lower_copy(map_config.resource_configs[i].name)==boost::algorithm::to_lower_copy(resource_name)){
            resource_id=i;
            break;
          }
        }
        if(resource_id==9999){
          SPDLOG_ERROR("Invalid resource_id format or name not found");
          continue;
        }
      }
      // Find digits in integer: https://stackoverflow.com/a/1489928
      if(resource==nullptr)command.erase(0, resource_id > 0 ? (int)log10((double)resource_id) + 1 : 1);
      else command.erase(0, resource->length());
      if (command[0] != ' ')
      {
        SPDLOG_ERROR("Syntax error: space character must follow resource ID");
        continue;
      }
      command.erase(0, 1); // remove space character
      Kilogram amount;
      try
      {
        amount = std::stoui(command.c_str());
      }
      catch (const std::exception &e)
      {
        SPDLOG_ERROR("Invalid format for amount");
        continue;
      }
      if (bot == nullptr)
      {
        SPDLOG_ERROR("Bot ID not set. Use bot_id <BOT ID> to set.");
        continue;
      }
      response_text = bot->Transfer(target_id, target_x, target_y, resource_id, amount);
      if (boost::algorithm::starts_with(response_text, "{\"err"))
      {
        SPDLOG_ERROR(response_text);
        continue; // quit if exception occurs
      }
      else
      {
        SPDLOG_INFO(response_text);
        WAIT_TILL_CHECKPOINT();
      }
    }
    else if (command == "sudo_mode")
    {
      if (sudo::sudo_mode == 1)
      {
        SPDLOG_INFO("Sudo mode already enabled");
        continue;
      }
      sudo::set_sudo_mode(1);
    }
    else if (command == "restart_game")
    {
      if (sudo::sudo_mode == 1)
      { // if admin mode
        exiting = true;
        SPDLOG_INFO(game->RestartGame());
        exit(EXIT_SUCCESS);
      }
      else
      {
        SPDLOG_ERROR("Sudo mode is required.");
      }
    }
    else
    {
      for(size_t index=0;index<command.length();index++){
        if(command[index]==' '){
          command.erase(index,command.length()-index);
          break;
        }
      }
      SPDLOG_ERROR("Invalid command {}", command);
      continue;
    }
  }
}

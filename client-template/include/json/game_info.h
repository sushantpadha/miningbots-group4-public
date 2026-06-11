

namespace miningbots::json {
    struct Game {
        GameId game_id;
        int current_players;
        std::string game_name;
        GameStatus game_status;
        int max_players;
    };
}
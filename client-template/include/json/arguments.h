#include "base_types.h"
#include <climits>
namespace miningbots::json {
    struct ArgumentsMap
    {
        uint64_t pkey=ULLONG_MAX; // player key
        std::string pname="!"; // player name
        std::string shostname="-1"; // server hostname
        std::string sconf="!"; /// server config file
        std::string pconf="!";
        int sport=65536; // server port
        int securityon=2;
    };
    
}

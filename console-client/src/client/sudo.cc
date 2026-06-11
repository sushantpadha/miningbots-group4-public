#include "spdlog/spdlog.h"
#include "client/sudo.h"

namespace sudo {
    int sudo_mode=0;
    int set_sudo_mode(int sudo_mode_){
        if(sudo_mode_==0 || sudo_mode_==1){
            sudo_mode=sudo_mode_;
            SPDLOG_WARN("sudo: sudo mode is now {}",sudo_mode);
            return true;
        } else {
            SPDLOG_ERROR("sudo: invalid mode: {}",sudo_mode_);
            return false;
        }
    }
}
#pragma once

#include "../base_types.h"
#include <cstdint>
#include <string>

namespace miningbots::json {

struct ResourceConfig {
  std::string name{""};
  Microsecond mine_interval{100000};
  Energy_t mine_energy_per_interval{200};
  uint16_t mine_amount_per_interval{20};
  Rarity_t rarity{0.0};
  // Run 2: tier-1 = any miner; tier-2 (Silicon) needs a variant with
  // can_mine_tier2. Intermediates / finished goods are not mined (rarity 0).
  uint8_t mine_tier{1};
};

} // namespace miningbots::json
#pragma once

#include "../base_types.h"
#include "json/variant.h"

namespace miningbots::json {

// Per-variant stats published in MapConfig::variant_configs (Run 2). A `0`
// field means "not applicable to this variant". cargo_capacity == -1 means
// unlimited (factory). When scan_radius / scan_max_distance are non-zero they
// override the global action_scan_* for that variant.
struct VariantConfig {
  Variant variant{Variant::kMiningBot};
  int cargo_capacity{100};
  float speed_multiplier{1.0f};
  bool can_mine{false};
  bool can_mine_tier2{false};
  Kilometer scan_radius{0};
  Kilometer scan_max_distance{0};
  Kilometer buff_radius{0};
  float mine_speed_multiplier{1.0f};
  Kilometer blast_radius{0};
  Kilometer aim_radius{0};
  Energy_t build_energy{0};   // 0 → use global action_buildbot_energy
  Microsecond build_time{0};  // 0 → use global action_buildbot_interval
};

} // namespace miningbots::json

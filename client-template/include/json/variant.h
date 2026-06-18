#pragma once

#include <glaze/glaze.hpp>
#include <string>

namespace miningbots::json {

// Run 2 bot roster. kFactoryBot / kMiningBot keep their original ordinals so
// any persisted/default state stays valid; the four specialised variants are
// appended.
enum class Variant {
  kFactoryBot,
  kMiningBot,
  kAdvancedMinerBot,
  kHaulerBot,
  kScoutBot,
  kDisruptorBot
};

// Wire name expected by /build_bot's `variant` field (and used as the
// `action_buildbot_resource_cost` / `variant_configs` map keys). Mirrors the
// glaze meta names below so the two never drift.
inline std::string VariantName(Variant v) {
  switch (v) {
  case Variant::kFactoryBot:
    return "kFactoryBot";
  case Variant::kMiningBot:
    return "kMiningBot";
  case Variant::kAdvancedMinerBot:
    return "kAdvancedMinerBot";
  case Variant::kHaulerBot:
    return "kHaulerBot";
  case Variant::kScoutBot:
    return "kScoutBot";
  case Variant::kDisruptorBot:
    return "kDisruptorBot";
  }
  return "kMiningBot";
}

} // namespace miningbots::json

template <> struct glz::meta<miningbots::json::Variant> {
  using enum miningbots::json::Variant;
  static constexpr auto value =
      enumerate(kFactoryBot, kMiningBot, kAdvancedMinerBot, kHaulerBot,
                kScoutBot, kDisruptorBot);
};

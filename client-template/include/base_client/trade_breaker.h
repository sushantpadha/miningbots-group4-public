#pragma once

#include <atomic>

namespace miningbots {

// Circuit breaker for the Run-3 market. The market endpoints run on the
// websocket callback thread; if the real server's market is dead it hangs/404s
// every /buy. A per-request timeout stops one call hanging forever, but the
// strategy re-issues a buy EVERY tick (the raw it wanted never fills), so the
// factory spends every tick on a failing trade instead of crafting → an
// effective freeze. This breaker trips after a few consecutive trade failures:
// the HTTP layer records ok()/fail() per call, and MaybeTrade stops generating
// any trade once Dead() is set, so the bot reverts cleanly to mining/crafting.
struct TradeBreaker {
  static inline std::atomic<int> consecutive_fails{0};
  static inline std::atomic<bool> dead{false};
  static constexpr int kTripAfter = 3;

  static void Ok() { consecutive_fails.store(0); }
  static void Fail() {
    if (consecutive_fails.fetch_add(1) + 1 >= kTripAfter)
      dead.store(true);
  }
  static bool Dead() { return dead.load(); }
};

} // namespace miningbots

#pragma once

#include "base_types.h"
#include <vector>

namespace miningbots::json {

// One seed fair price from /trade_config market_initial_prices.
struct MarketPrice {
  ResourceId id{0};
  int price{0};
};

// GET /trade_config — all Run 3 market balance values. Field names must match
// the server JSON keys exactly (glaze parses by name). Delays are microseconds.
struct TradeConfig {
  long market_maker_start_delay{30000000};
  long market_refresh_interval{10000000};
  int market_tiers{5};
  int market_tier_base_qty{10};
  int market_tier_qty_step{10};
  int market_spread{2};
  int market_tier_price_step{1};
  double market_price_drift_factor{0.05};
  int market_price_min{1};
  int market_price_max{100};
  std::vector<MarketPrice> market_initial_prices;
  int market_holding_cap_base{200};
  int market_holding_cap_per_bot{150};
  int market_tax_step_pct{20};
  int market_tax_energy_per_step{20};
  int market_tax_max_pct{400};

  // Seed fair price for a resource (granite/unit), or 0 if not listed.
  int SeedPrice(ResourceId id) const {
    for (const auto &p : market_initial_prices)
      if (p.id == id)
        return p.price;
    return 0;
  }
};

} // namespace miningbots::json

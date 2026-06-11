#pragma once

// StrategyParams: every tunable knob in one place (DESIGN v3 §10, E1).
// Derived once at startup from /map_config + map dimensions, so scaling to a
// larger map is a re-evaluation of the size-derived rows — not a code change.
// The values below are the <=30x30 instantiation; the formulas yield the right
// numbers at any size.

#include "json/map_config.h"

#include <algorithm>

namespace miningbots::client {

struct StrategyParams {
  // --- size-DERIVED (E1): formula → value at 30x30 -----------------------
  int far_tile_dist{7};   // diag/8  → beyond this, far-tile accumulation may engage
  int accum_load{200};    // accumulation cap when far-tile accumulation is enabled

  // --- size-INVARIANT (config-/quota-driven) -----------------------------
  int max_miners_hard{8}; // stability ceiling; the EV gate usually stops earlier
  int build_margin{50};   // keep this much Remaining of the cost resource spare
  int return_margin{80};  // energy slack on top of the return-trip estimate
  float safety_factor{1.1f};   // low → greedy Harvest entry (S3)
  int harvest_threshold{80};   // total Remaining mass below which we force Harvest

  // Scan scoring weights (§7).
  float scan_alpha{0.5f};   // distance penalty
  float scan_beta{100.0f};  // reserved-center hard block
  float scan_gamma{2.0f};   // scarce-resource direction bonus

  // Far-tile accumulation is off by default (baseline = one energy-burst then
  // haul); flip on for tuning / larger maps.
  bool far_tile_accumulation{false};

  static StrategyParams Derive(const json::MapConfig &c) {
    StrategyParams p;
    int diag = (int)c.max_x + (int)c.max_y;
    p.far_tile_dist = std::max(1, diag / 8);
    p.accum_load = std::max(100, p.far_tile_dist * 25);
    // Fleet cap scales with map area. On a small/crowded map, too many bots
    // pile up around the single factory tile (only 4 orthogonal exits) and
    // gridlock — a flooded 30x30 deadlocks with no winner. ~1 bot per 300
    // cells → 3 total on 30x30, growing to 8 on a large map.
    long area = (long)c.max_x * (long)c.max_y;
    p.max_miners_hard = (int)std::max(2L, std::min(8L, area / 300));
    return p;
  }
};

} // namespace miningbots::client

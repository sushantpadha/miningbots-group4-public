#pragma once

// StrategyParams: every tunable knob in one place (DESIGN v3 §10, E1).
// Derived once at startup from /map_config + map dimensions, so scaling to a
// larger map is a re-evaluation of the size-derived rows — not a code change.
// The values below are the <=30x30 instantiation; the formulas yield the right
// numbers at any size.

#include "json/map_config.h"

#include <algorithm>
#include <cstdlib>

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

  // --- Run 2 fleet plan (size-derived) ------------------------------------
  // Build order is Scouts → a few plain miners → the advanced-miner fleet, then
  // craft everything. Haulers are disabled for now (target 0). Scouts buff
  // mining clusters; plain miners give early tier-1 throughput cheaply so we can
  // afford the advanced fleet sooner.
  int target_advanced_miners{4};
  int target_basic_miners{3};      // plain MiningBots built before the adv fleet
  int target_haulers{0};           // haulers OFF for now
  int target_scouts{0};            // scouts OFF — factories scan in early phases
  // Extra factories beyond the original (the "assembler"). These act as
  // refineries: they mass-craft intermediates in parallel and dock with the
  // assembler to hand them over. Built as soon as affordable.
  // DROPPED to 0 (was 2). Batch data was unambiguous: single factory scored
  // 14-18 Rocket Parts, but as soon as a 2nd factory was built the run collapsed
  // to ~2 — its 400-Vibranium price + the mining diverted to fund it starve the
  // rocket chain, and a refinery only crafts Steel/Composite while the real
  // binding constraint every game was Unobtanium (which it cannot help with).
  // Harden the single assembler instead.
  int target_extra_factories{0};
  // A refinery ships its cargo to the assembler once it holds this many crafted
  // intermediates (Steel/Composite). The assembler concentrates the scarce
  // Silicon and assembles the Silicon-dependent finals (Circuit/Reactor/Rocket).
  int refinery_ship_threshold{20};
  // Keep at least this much of every still-needed raw in the factory bin; a raw
  // below it is treated as scarce so miners top it up (stops the binding rare
  // input — e.g. Unobtanium — from starving while common raws overstock).
  int factory_raw_buffer{30};
  int hauler_deliver_fraction{60}; // % of cargo cap at which a hauler heads home
  // Scout "leash": extra slack beyond buff radius before a scout re-chases the
  // (moving) miner-cluster centroid. Hysteresis so a jittering centroid doesn't
  // make the scout ping-pong on the spot every tick.
  int scout_leash_slack{3};

  // --- Run 2 mobile factory (E4) ------------------------------------------
  int relocate_min_gain{8};   // min tiles of haul saving to justify a move
  int relocate_cooldown{40};  // ticks between factory relocations (anti-thrash)
  // The factory only relocates when it has nothing to build/craft right now AND
  // its energy is at least this % of max — so a move never starves the next
  // craft (spending energy on moves was causing crafting stalls).
  int relocate_energy_frac{90};

  // Scan scoring weights (§7).
  float scan_alpha{0.5f};   // distance penalty
  float scan_beta{100.0f};  // reserved-center hard block
  float scan_gamma{2.0f};   // scarce-resource direction bonus
  float scan_delta{3.0f};   // local resource-cluster density bonus (clusters
                            // predict more undiscovered deposits nearby)

  // Far-tile accumulation is off by default (baseline = one energy-burst then
  // haul); flip on for tuning / larger maps.
  bool far_tile_accumulation{false};

  // exp8: keep extra factories stacked on the assembler (parallel crafting with
  // instant transfer) instead of stationing them out. A/B via MB_COLOCATE=1.
  bool colocate_factories{false};

  // Run 3 trading (A/B). trading: master enable (assembler buys scarce raws with
  // granite). buy_silicon: skip the advanced miner, buy Silicon from the market
  // instead. buy_intermediates: buy Steel/Composite to offload the crunch.
  bool trading{false};
  bool buy_silicon{false};
  bool buy_intermediates{false};
  // silicon_assist (MB_SI_ASSIST): buy Silicon to SUPPLEMENT the advanced miner
  // (unlike buy_silicon, KEEPS the adv miner) and buy ONLY Silicon (not tier-1
  // raws we can mine cheaply). For maps where Silicon is too map-scarce to mine
  // the ~400 units 20 rockets need — the miner covers what it can, the market
  // tops up the shortfall. Implies trading.
  bool silicon_assist{false};
  // market_pump (MB_MARKET_PUMP): buy the Rocket's DIRECT inputs (Circuit +
  // Reactor Core) outright with granite at an aggressive limit — bypasses the
  // assembler's per-rocket sub-assembly crafting energy (the throughput ceiling)
  // and hikes those prices to deny rivals cheap intermediates. Implies trading.
  bool market_pump{false};
  // parallel_assembly (MB_PARALLEL_ASM): the deepest market exploit. The single
  // assembler's FINAL Rocket-Part craft (2,000,000us each) is serial and is the
  // hard ceiling on win time — buying sub-assemblies (market_pump) only speeds
  // the RAMP, not the 20-rocket total. This spreads the final assembly across N
  // extra factories: each stations out near granite, buys its OWN rocket inputs
  // with the granite local miners feed it, crafts Rocket Parts in parallel, and
  // ships the finished finals back to the assembler (which holds the win). Wins
  // only if the market has the liquidity to supply N factories — UNVERIFIED on
  // the real server, so strictly flag-gated; the default fleet is untouched.
  bool parallel_assembly{false};

  // scout_buff (MB_SCOUT_BUFF): once the advanced miner exists AND the assembler
  // holds SURPLUS Steel (above scout_steel_surplus), build ONE kScoutBot (4 Steel)
  // and park it on the mining cluster. Two wins: (1) drains surplus Steel that
  // would otherwise pile up (holding-cap/tax pressure), (2) its buff_radius speeds
  // the miners feeding the chain. Never fires when Steel is tight (the crunch
  // input), so it can't starve rocket assembly. A/B — default off.
  bool scout_buff{false};
  int scout_steel_surplus{12}; // build the scout only above this much spare Steel
  // holding_aware (MB_HOLDING_AWARE, default ON): respect the market holding tax.
  // Total holdings (all our bots' cargo) over the cap (base + per_bot × non-factory
  // bots) cut EVERY bot's energy regen — at 400% over, regen is ZERO (a death
  // spiral: over-mined raws pile up, regen collapses, crafting stalls, more raws
  // arrive). When holdings reach the cap we stop BULK mining (nearest/stockpile/
  // any) and mine only the binding scarce/tier-2 raws the chain is short on, so
  // regen stays full and the factory crafts the backlog down. Delivering is always
  // allowed (it moves cargo between our bots — total holdings unchanged).
  // DEFAULT OFF: mock A/B (real recipes + tax, winnable map) showed the throttle
  // LOSES — blind k20 2787 vs aware 3555 (+27%). On a properly-resourced map the
  // tax is a tolerable regen drag, not a spiral; idling miners at the cap costs
  // more throughput than the tax does. (The "spiral" first observed was a Silicon-
  // STARVED mock map: crafting halted on exhaustion and raws piled up as a SYMPTOM
  // — the cure for THAT is BUYING the scarce input, not throttling mining.) Kept
  // DEFAULT OFF. The throttle CANNOT help: once over cap, only CRAFTING reduces
  // holdings (idling/scouting miners doesn't), and crafting is regen-bound anyway
  // — so throttling just wastes miner time. Measured: aware@cap +41%, aware@1.3×
  // +26% vs off, both slower; and by the time regen hits 0 (≈2× cap) the spawn is
  // already deadlocked, too late to throttle. The death-spiral spawn seen in the
  // crowded 4-player mock is a contention artifact (the real 100x100 spreads
  // resources, so holdings accumulate slowly). Flag kept for experiments only.
  bool holding_aware{false};
  double holding_throttle_factor{1.3};
  // hard_block_explore (MB_HARDBLOCK, default ON): if the chain NEVER started (no
  // intermediate ever crafted) well past the ramp AND a needed raw was never seen,
  // miners explore for it instead of piling useless commons. Progress-gated so it
  // can't fire in normal play. A/B kill-switch while tuning.
  bool hard_block_explore{true};
  // build_reserve (MB_BUILD_RESERVE, default ON): in the rocket-demand craft path,
  // don't craft an intermediate if doing so drains a CRAFTED component the pending
  // build needs (e.g. Steel→Composite starving the Advanced Miner's 10 Steel). Inert
  // once the fleet is built (early in healthy games); rescues Copper/Steel-tight
  // spawns where the adv miner never built → no Silicon → 0 rockets. A/B kill-switch.
  bool build_reserve{true};
  // relocate_early (MB_RELOCATE_EARLY): allow the assembler to relocate toward the
  // demand/miner centroid during Bootstrap/Expand at a LOWER energy floor, for the
  // bad-spawn case where the whole resource field is far from spawn. Frozen once
  // the crunch starts (a Rocket Part exists) so it never disturbs final assembly.
  bool relocate_early{false};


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
    // Run 2 fleet, scaled to map area (100x100 → ~6 advanced, 3 haulers, 2
    // scouts; tiny maps stay lean to avoid factory-tile gridlock).
    // A SMALL advanced-miner fleet is enough to supply Silicon (you need ~40
    // Silicon total for 20 rockets, which 2-3 miners cover). A big fleet just
    // inflates Composite/Steel demand and starves the chain that builds it.
    // EXACTLY ONE advanced miner. Batch data: 1 adv miner → 18 Rockets; 3 →
    // 10. Each extra advanced miner costs 10 Steel + 10 Composite — the very
    // intermediates a Rocket Part needs — to mine more Silicon, which is NEVER
    // the binding constraint (that is Unobtanium, a tier-1 raw any plain miner
    // can dig). One advanced miner supplies all the Silicon 20 Rockets need;
    // every extra one cannibalises rocket crafting. Plain miners (cheap, paid in
    // raw Vibranium, no crafted intermediates) carry the Unobtanium/raw bulk.
    p.target_advanced_miners = 1;
    // exp3 (2026-06-15): 1 plain miner wins 4/4 clean at k20~4058 vs the old
    // 3-5 default's ~5460 (-26% ticks), and raws stay un-starved (Unob 0-4 left).
    // Fewer miners = less cargo counted as InFlight, so NetDemand stays accurate
    // and the assembler never mis-prioritises the crunch. Don't drop to 0 — the
    // lone adv miner can't cover all tier-1 raws plus Silicon.
    p.target_basic_miners = 1;
    // A/B overrides (no recompile): MB_ADV_MINERS / MB_BASIC_MINERS.
    if (const char *e = std::getenv("MB_ADV_MINERS"))
      p.target_advanced_miners = std::atoi(e);
    if (const char *e = std::getenv("MB_BASIC_MINERS"))
      p.target_basic_miners = std::atoi(e);
    p.target_haulers = 0; // disabled for now
    p.target_scouts = 0;  // disabled — the single factory scans early
    p.target_extra_factories = 0; // single-assembler plan (2nd factory tanked the
                                  // run 14-18 → ~2; see the field-default comment)
    // A/B override: set MB_EXTRA_FACTORIES=N to re-enable refineries for a
    // comparison run WITHOUT recompiling. Default (unset) stays single-assembler.
    if (const char *e = std::getenv("MB_EXTRA_FACTORIES"))
      p.target_extra_factories = std::atoi(e);
    // exp8 (A/B): co-located parallel crafting. The extra factory STAYS stacked
    // on the assembler (instant transfer, 0 haul) and offloads Steel/Composite so
    // the assembler's energy goes to the Silicon-gated finals. Plain miners
    // balance-feed both stacked factories. MB_COLOCATE=1 (use with EXTRA_FACTORIES).
    if (const char *e = std::getenv("MB_COLOCATE"))
      p.colocate_factories = std::atoi(e) != 0;
    if (const char *e = std::getenv("MB_TRADE"))
      p.trading = std::atoi(e) != 0;
    if (const char *e = std::getenv("MB_BUY_SILICON"))
      p.buy_silicon = std::atoi(e) != 0;
    if (const char *e = std::getenv("MB_BUY_INTERMEDIATES"))
      p.buy_intermediates = std::atoi(e) != 0;
    if (const char *e = std::getenv("MB_MARKET_PUMP"))
      p.market_pump = std::atoi(e) != 0;
    if (const char *e = std::getenv("MB_SCOUT_BUFF"))
      p.scout_buff = std::atoi(e) != 0;
    if (const char *e = std::getenv("MB_RELOCATE_EARLY"))
      p.relocate_early = std::atoi(e) != 0;
    if (const char *e = std::getenv("MB_HOLDING_AWARE"))
      p.holding_aware = std::atoi(e) != 0;
    if (const char *e = std::getenv("MB_HOLD_FACTOR"))
      p.holding_throttle_factor = std::atof(e);
    if (const char *e = std::getenv("MB_SI_ASSIST"))
      p.silicon_assist = std::atoi(e) != 0;
    if (const char *e = std::getenv("MB_HARDBLOCK"))
      p.hard_block_explore = std::atoi(e) != 0;
    if (const char *e = std::getenv("MB_BUILD_RESERVE"))
      p.build_reserve = std::atoi(e) != 0;
    if (p.silicon_assist)
      p.trading = true; // buys Silicon via MaybeTrade, gated on trading
    if (p.market_pump)
      p.trading = true; // pump buys via MaybeTrade, gated on trading
    // buy_silicon kills the whole adv-miner ramp: Silicon is the only reason for
    // the advanced miner (10 Steel + 10 Composite to build), and we can just BUY
    // Silicon (~12 g). Drop the adv miner; the market supplies Silicon. Buying is
    // routed through MaybeTrade, which is gated on `trading` — so buy_silicon
    // MUST imply trading, else we'd strip the only Silicon source with nothing to
    // replace it (guaranteed 0 rockets). Implied here so the flag isn't a footgun.
    if (p.buy_silicon) {
      p.target_advanced_miners = 0;
      p.trading = true;
    }
    // parallel_assembly: spread the serial final craft across extra factories,
    // each buying its own inputs. Implies pump+trading; needs >=1 extra factory
    // and they must station OUT (not co-located) so local miners feed each one
    // granite to trade with. MB_PARALLEL_FACTORIES sets the count (default 2).
    if (const char *e = std::getenv("MB_PARALLEL_ASM"))
      p.parallel_assembly = std::atoi(e) != 0;
    if (p.parallel_assembly) {
      p.market_pump = true;
      p.trading = true;
      // Co-locate the factories: plain miners then balance-feed their whole load
      // (granite included) to whichever factory holds the LEAST cargo, so a
      // refinery that has spent its granite buying inputs gets re-funded — the
      // distributed model's funding mechanism. Finals ship 1 tile to the
      // assembler.
      p.colocate_factories = true;
      if (p.target_extra_factories < 1)
        p.target_extra_factories = 2;
      if (const char *e = std::getenv("MB_PARALLEL_FACTORIES"))
        p.target_extra_factories = std::atoi(e);
    }
    p.relocate_min_gain = std::max(4, diag / 12);
    return p;
  }
};

} // namespace miningbots::client

// NOTE: textual fragment #included INSIDE class Commander (see commander.h).
// Pure relocation from the old monolith — no logic change. Swap this file
// to try a different approach for: Build trigger — fields the specialised fleet

  // ======================================================================
  //  Build trigger — fields the specialised fleet (intermediate-gated)
  // ======================================================================

  std::optional<json::Variant> WantBuild(const World &world, Phase phase) const {
    if (phase == Phase::Converge)
      return std::nullopt;

    // Run-1 fallback: build plain mining bots, EV-gated, up to the area cap.
    if (!world.IsRun2()) {
      if (CountMiners(world) >= params_.max_miners_hard)
        return std::nullopt;
      if (!FactoryAffords(world, json::Variant::kMiningBot))
        return std::nullopt;
      return Run1BuildEv(world) ? std::optional(json::Variant::kMiningBot)
                                : std::nullopt;
    }

    // Build order (user-directed multi-factory): ONE advanced miner first to get
    // the scarce Silicon flowing, THEN the first extra FACTORY (a refinery that
    // parallelises Steel/Composite crafting — the single assembler is the
    // crafting bottleneck), THEN the rest of the advanced-miner fleet, then any
    // remaining factories, then basic miners. CountVariant(kFactoryBot) includes
    // the assembler, so target 2 = assembler + 1 refinery.
    struct Step {
      json::Variant v;
      int target;
      bool block; // a milestone we WAIT for (bank toward it) instead of skipping
    };
    // Single-assembler plan (extra factories dropped — see strategy_params). One
    // advanced miner first to get Silicon flowing, then the cheap plain-mining
    // fleet for raw throughput, then the full advanced-miner fleet (Silicon +
    // Unobtanium reach — the binding constraints). No factory builds: the 400-Vib
    // price collapsed the run. Extra factory steps are appended only if
    // target_extra_factories > 0 (currently 0).
    std::vector<Step> steps;
    // buy_silicon: skip the advanced miner entirely — we buy Silicon from the
    // market instead, so build only the cheap plain-mining fleet.
    if (params_.buy_silicon) {
      steps = {{json::Variant::kMiningBot, targets_.basic_miners, false}};
    } else {
      // Ramp-help: a starved ramp (the lone miner can't haul the adv miner's
      // inputs fast enough, so the factory idles and the adv miner is funded very
      // late) gets ONE cheap basic miner FIRST to speed the haul. Authorised only
      // when RampScaleMiners has tripped (ramp_help_miners_ > 0) — never on compact
      // spawns, so the steady-state single-miner optimum is preserved.
      if (ramp_help_miners_ > 0 && start_basic_miners_ >= 0 &&
          world.CountVariant(json::Variant::kAdvancedMinerBot) < 1)
        steps.push_back({json::Variant::kMiningBot,
                         start_basic_miners_ + ramp_help_miners_, false});
      steps.push_back({json::Variant::kAdvancedMinerBot, 1, false});
      // scout_buff: ONE scout right after the adv miner, but only when Steel is
      // genuinely surplus (≥ scout_steel_surplus) so its 4-Steel cost never robs
      // the rocket chain. Parks on the mining cluster to buff the feeders and
      // drains the Steel pile that would otherwise risk the holding cap.
      if (params_.scout_buff &&
          world.CountVariant(json::Variant::kAdvancedMinerBot) >= 1 &&
          world.FactoryHolding(6) >= params_.scout_steel_surplus)
        steps.push_back({json::Variant::kScoutBot, 1, false});
      steps.push_back({json::Variant::kMiningBot, targets_.basic_miners, false});
      steps.push_back(
          {json::Variant::kAdvancedMinerBot, targets_.advanced_miners, false});
    }
    if (params_.target_extra_factories > 0)
      steps.push_back(
          {json::Variant::kFactoryBot, 1 + params_.target_extra_factories, false});
    // Opportunistic endgame factory: if we ALREADY hold the surplus to pay for a
    // 2nd factory and still finish the rocket chain, build it now to parallelise
    // the crafting crunch. Independent of the planned build order / target count.
    if (OpportunisticFactoryAffordable(world))
      return json::Variant::kFactoryBot;
    for (const Step &s : steps) {
      if (world.CountVariant(s.v) >= s.target)
        continue;
      if (config_.BuildCost(s.v).empty())
        continue; // server didn't publish a cost — unbuildable this match
      if (FactoryAffords(world, s.v))
        return s.v;
      // Not affordable yet. A `block` milestone (the first refinery) is one we
      // COMMIT to: stop here and let miners bank its cost (mainly 400 Vibranium)
      // rather than racing ahead to build cheaper bots that would spend the very
      // Vibranium we are trying to save (a MiningBot costs 50 Vib). Blocking is
      // safe even if the factory never becomes affordable — the assembler keeps
      // crafting the rocket chain while blocked, so the win still progresses.
      if (s.block)
        return std::nullopt;
    }
    return std::nullopt;
  }

  // We are actively saving up for the first extra factory (a refinery): the first
  // advanced miner exists (Silicon flowing), we hold fewer than 2 factories, the
  // refinery is not yet affordable but the raws to afford it DO exist. While true,
  // miners dump into the factory's cost resources (400 Vibranium + 50 Adamantite)
  // so the refinery actually gets built — its 400-Vibranium price never banks on
  // demand-driven mining alone.
  bool FactoryBuildPending(const World &world) const {
    if (params_.target_extra_factories <= 0)
      return false; // single-assembler plan — never fund/bank for a 2nd factory
    if (!world.IsRun2())
      return false;
    if (world.CountVariant(json::Variant::kFactoryBot) >= 2)
      return false; // already have the refinery
    if (world.CountVariant(json::Variant::kAdvancedMinerBot) < 1)
      return false; // first advanced miner comes before we fund the factory
    if (world.CountVariant(json::Variant::kMiningBot) < targets_.basic_miners)
      return false; // build the mining fleet first, THEN fund (banks faster)
    if (FactoryAffords(world, json::Variant::kFactoryBot))
      return false; // affordable now — WantBuild will build it this tick
    return true;    // committed: bank toward it (mirrors WantBuild's block)
  }

  // Soften funding: only a SMALL number of plain miners chase Vibranium for the
  // refinery at once — the rest keep mining the rocket chain. Over-funding (every
  // miner on Vibranium) once banked 360 Vib while starving the Steel chain to 0
  // rockets. Funders = the `kMaxFunders` lowest-id plain MiningBots (advanced
  // miners never fund: they are the only Silicon source). Deterministic so the
  // same bots fund every tick (no thrash).
  bool IsDesignatedFunder(BotId id, const World &world) const {
    if (!FactoryBuildPending(world))
      return false;
    constexpr int kMaxFunders = 2;
    std::vector<BotId> miners;
    for (const auto &[bid, st] : world.our_bots)
      if (st.variant == json::Variant::kMiningBot)
        miners.push_back(bid);
    std::sort(miners.begin(), miners.end());
    for (int i = 0; i < (int)miners.size() && i < kMaxFunders; ++i)
      if (miners[i] == id)
        return true;
    return false;
  }

  // The factory-cost raw a miner should fetch RIGHT NOW to fund the refinery, or
  // nullopt when every cost line is already banked (or no factory is pending).
  // Vibranium first (it is the dominant 400-unit line), then Adamantite.
  std::optional<ResourceId> FactoryFundResource(const World &world) const {
    if (!FactoryBuildPending(world))
      return std::nullopt;
    for (const auto &cost : config_.BuildCost(json::Variant::kFactoryBot)) {
      if (world.FactoryHolding(cost.id) + detail::InFlight(world, cost.id) <
          cost.amount)
        return cost.id;
    }
    return std::nullopt;
  }

  bool FactoryAffords(const World &world, json::Variant v) const {
    for (const auto &cost : config_.BuildCost(v))
      if (world.FactoryHolding(cost.id) < cost.amount)
        return false;
    return !config_.BuildCost(v).empty();
  }

  // ---- Opportunistic endgame 2nd factory (surplus-funded, never banked) -----
  // The endgame crafting crunch (1→20 Rockets ≈ 150 s) is energy-bound at the
  // single assembler; a 2nd factory parallelises it. Built ONLY from genuine
  // surplus so it can never starve the chain. See docs/endgame-2nd-factory-*.md.

  // kg of raw `raw` consumed to craft ONE `out` through the recipe DAG.
  int RawPerUnit(ResourceId out, ResourceId raw, int depth = 0) const {
    if (depth > 6)
      return 0;
    int rid = RecipeIdFor(out);
    if (rid < 0)
      return out == raw ? 1 : 0; // `out` is itself a raw
    int total = 0;
    for (const auto &in : config_.craft_recipes[rid].inputs)
      total += in.amount * RawPerUnit(in.id, raw, depth + 1);
    return total;
  }

  // Rocket Parts still to make (win target minus what the assembler holds).
  int RemainingFinals(const World &world) const {
    int target =
        config_.win_condition.empty() ? 0 : config_.win_condition.front().amount;
    return std::max(0, target - world.FactoryHolding(FinalGoodId()));
  }

  // The factory's dominant cost raw (the 400-unit line = Vibranium): what spare
  // miners stockpile toward.
  ResourceId FactoryDominantCostRaw() const {
    ResourceId best = 0;
    int amt = -1;
    for (const auto &c : config_.BuildCost(json::Variant::kFactoryBot))
      if (c.amount > amt) {
        amt = c.amount;
        best = c.id;
      }
    return best;
  }

  // Build the opportunistic factory NOW? Only when the assembler ALREADY holds
  // the full build cost PLUS every remaining Rocket's share of each cost raw — so
  // even if mining stopped the instant we pay, the chain still finishes. Pure
  // surplus: never banks, never diverts demand mining, so it cannot reproduce the
  // starvation that sank the planned 2nd factory. On Vibranium-poor maps the
  // surplus never appears and this simply never fires.
  bool OpportunisticFactoryAffordable(const World &world) const {
    if (!world.IsRun2())
      return false;
    if (world.CountVariant(json::Variant::kFactoryBot) >= 2)
      return false;
    if (world.CountVariant(json::Variant::kAdvancedMinerBot) < 1)
      return false;
    auto cost = config_.BuildCost(json::Variant::kFactoryBot);
    if (cost.empty())
      return false;
    int rem = RemainingFinals(world);
    if (rem <= 0)
      return false; // already (essentially) won — no payoff
    for (const auto &c : cost) {
      int chain_reserve = RawPerUnit(FinalGoodId(), c.id) * rem;
      if (world.FactoryHolding(c.id) < c.amount + chain_reserve)
        return false;
    }
    return true;
  }

  // True while we WANT the opportunistic factory but can't yet afford it. Spare
  // (stockpiling) miners use this to fetch Vibranium and build the surplus —
  // safe because it only consumes idle capacity (the assembler is energy-bound,
  // not raw-bound, during the crunch).
  bool OpportunisticFactoryWanted(const World &world) const {
    if (!world.IsRun2())
      return false;
    if (world.CountVariant(json::Variant::kFactoryBot) >= 2)
      return false;
    if (world.CountVariant(json::Variant::kAdvancedMinerBot) < 1)
      return false;
    if (config_.BuildCost(json::Variant::kFactoryBot).empty())
      return false;
    // Only once Rocket Parts are flowing (the crunch), never during the ramp.
    return world.FactoryHolding(FinalGoodId()) >= 1 &&
           !OpportunisticFactoryAffordable(world);
  }

  // Run-1 EV gate: a new miner must mine back its cost before the game ends.
  bool Run1BuildEv(const World &world) const {
    int build_cost_kg = 0;
    for (const auto &cost : config_.MiningBotBuildCost()) {
      if (world.Remaining(cost.id) <= cost.amount + params_.build_margin)
        return false;
      build_cost_kg += cost.amount;
    }
    double per_miner = PerMinerRate(world);
    int miners = std::max(1, CountMiners(world));
    int total_remaining = 0;
    for (const auto &[id, req] : world.quota_required)
      total_remaining += world.Remaining(id);
    double fleet_rate = std::max(0.001, miners * per_miner);
    double t_remaining = total_remaining / fleet_rate;
    double build_s = (double)config_.action_buildbot_interval / 1e6;
    double new_yield = per_miner * std::max(0.0, t_remaining - build_s);
    return new_yield > build_cost_kg;
  }

  double PerMinerRate(const World &world) const {
    double recharge_per_s =
        (double)config_.energy_recharge_per_interval /
        std::max(1.0, (double)config_.energy_recharge_interval / 1e6);
    double sum = 0;
    int n = 0;
    for (ResourceId id : world.tracked_resources) {
      if (plan_.NetDemand(id) <= 0)
        continue;
      sum += (double)world.MineEnergyOf(id) / std::max(1, world.MineAmountOf(id));
      ++n;
    }
    double energy_per_kg = n ? sum / n : 10.0;
    return (recharge_per_s / std::max(0.001, energy_per_kg)) * kBuildEfficiency;
  }

  int CountMiners(const World &world) const {
    return world.CountVariant(json::Variant::kMiningBot) +
           world.CountVariant(json::Variant::kAdvancedMinerBot);
  }


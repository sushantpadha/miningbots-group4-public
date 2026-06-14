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
    std::vector<Step> steps = {
        {json::Variant::kAdvancedMinerBot, 1, false},
        {json::Variant::kMiningBot, targets_.basic_miners, false},
        {json::Variant::kAdvancedMinerBot, targets_.advanced_miners, false},
    };
    if (params_.target_extra_factories > 0)
      steps.push_back(
          {json::Variant::kFactoryBot, 1 + params_.target_extra_factories, false});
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


// NOTE: textual fragment #included INSIDE class Commander (see commander.h).
// Pure relocation from the old monolith — no logic change. Swap this file
// to try a different approach for: Refineries (extra factories)

  // ======================================================================
  //  Refineries (extra factories) — parallel intermediate crafting
  // ======================================================================

  static int HeldIn(const std::vector<json::ResourceChunk> &cargo,
                    ResourceId id) {
    int n = 0;
    for (const auto &c : cargo)
      if (c.id == id)
        n += c.amount;
    return n;
  }

  bool HasInputsIn(const std::vector<json::ResourceChunk> &cargo,
                   const json::CraftRecipe &r) const {
    for (const auto &in : r.inputs)
      if (HeldIn(cargo, in.id) < in.amount)
        return false;
    return true;
  }

  // A "final" output is a win-condition good (the Rocket Part). Every factory
  // crafts the full chain locally; only the FINISHED finals are consolidated to
  // the assembler (which holds the win) — that is all that needs moving.
  bool IsFinalOutput(ResourceId id) const {
    for (const auto &w : config_.win_condition)
      if (w.id == id)
        return true;
    return false;
  }

  // The win good (Rocket Part) id — what the assembler crafts toward.
  ResourceId FinalGoodId() const {
    return config_.win_condition.empty() ? 0 : config_.win_condition.front().id;
  }

  // Crafted intermediates held (craftable, non-final) — the Steel/Composite a
  // refinery makes and ships to the assembler.
  int IntermediateUnits(const std::vector<json::ResourceChunk> &cargo) const {
    int n = 0;
    for (const auto &c : cargo)
      if (c.amount > 0 && RecipeIdFor(c.id) >= 0 && !IsFinalOutput(c.id))
        n += c.amount;
    return n;
  }

  // A factory's next craft from its OWN cargo: highest-tier in-demand product
  // whose inputs are on hand and it can pay for. Each factory runs the full
  // chain locally (incl. Rocket Parts) so it stays self-sufficient.
  std::optional<int> PickCargoCraftRecipe(const World &world,
                                          const std::vector<json::ResourceChunk> &cargo,
                                          Energy_t energy) const {
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (plan_.NetDemand(r.output_id) <= 0)
        continue;
      if (!HasInputsIn(cargo, r))
        continue;
      return energy >= r.craft_energy ? std::optional<int>(recipe_id)
                                      : std::nullopt; // else bank energy
    }
    return std::nullopt;
  }

  bool CargoCraftShouldBank(const World &world,
                            const std::vector<json::ResourceChunk> &cargo,
                            Energy_t energy) const {
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (plan_.NetDemand(r.output_id) <= 0)
        continue;
      if (!HasInputsIn(cargo, r))
        continue;
      return energy < r.craft_energy;
    }
    return false;
  }

  // What a REFINERY should craft from its own cargo: the deepest-consumer
  // Silicon-free intermediate (Composite before Steel) whose inputs it holds.
  // Gated on the FINAL good still being owed — NOT on the intermediate's global
  // NetDemand. The global plan nets Steel/Composite against EVERY bot's cargo,
  // so once the assembler momentarily holds "enough" the refinery would idle on
  // a pile of raws (the hoard we saw: Vib=172, Adam starved, 3 Steel total). A
  // refinery's whole job is to keep converting raws→intermediates and shipping
  // them, so it crafts as long as Rocket Parts remain.
  std::optional<int> PickRefineryCraft(const World &world,
                                       const std::vector<json::ResourceChunk> &cargo,
                                       Energy_t energy) const {
    if (plan_.NetDemand(FinalGoodId()) <= 0)
      return std::nullopt; // win in hand — stop burning energy
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (!IsSiliconFreeCraft(world, r.output_id))
        continue; // Steel / Composite only — Silicon chain stays at the assembler
      if (!HasInputsIn(cargo, r))
        continue;
      return energy >= r.craft_energy ? std::optional<int>(recipe_id)
                                      : std::nullopt; // else bank energy
    }
    return std::nullopt;
  }

  bool RefineryCraftShouldBank(const World &world,
                               const std::vector<json::ResourceChunk> &cargo,
                               Energy_t energy) const {
    if (plan_.NetDemand(FinalGoodId()) <= 0)
      return false;
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (!IsSiliconFreeCraft(world, r.output_id))
        continue;
      if (!HasInputsIn(cargo, r))
        continue;
      return energy < r.craft_energy;
    }
    return false;
  }

  // A refinery factory (hybrid model): mass-craft the Silicon-FREE part of the
  // chain (Steel/Composite) from its own cargo — it has no Silicon, since the
  // advanced miners route that to the assembler — and ship a batch of those
  // intermediates (with any surplus raws) to the assembler, which concentrates
  // the scarce Silicon and assembles the Circuit/Reactor/Rocket finals. Idle
  // factories scan to reveal the map in the early game.
  Intent PickRefineryGoal(BotId id, const BotState &state, World &world) {
    Nav nav = Bfs(state.position, world);
    // parallel_assembly: this refinery is a full parallel ASSEMBLER. It buys its
    // own rocket inputs with the granite local miners feed it, crafts Rocket
    // Parts, and ships finished finals to the assembler (which holds the win) —
    // spreading the otherwise-serial 2M-us final craft across the fleet.
    if (params_.parallel_assembly) {
      // 1. Ship finished Rocket Parts to the assembler the moment we hold one.
      if (world.assembler_id != 0 && HeldIn(state.cargo, FinalGoodId()) > 0)
        if (auto d = MakeDeliveringTo(id, state, world, nav, world.assembler_id,
                                      world.factory_pos))
          return *d;
      // 2. Craft the highest-tier in-demand good we can (Rocket Part first).
      if (auto rid = PickCargoCraftRecipe(world, state.cargo, state.energy)) {
        IntentCrafting c;
        c.recipe_id = *rid;
        return c;
      }
      // 3. Buy our own rocket inputs with our granite.
      if (auto t = MaybeTradeCargo(world, state.cargo))
        return *t;
      // 4. A craft is ready but for energy — bank it.
      if (CargoCraftShouldBank(world, state.cargo, state.energy))
        return IntentIdle{};
      // 5. Otherwise fall through to stationing (get out among the miners so
      //    they feed us granite) / idle-recharge.
    }
    // 1. Ship a batch of intermediates (+ whatever else we hold) to the assembler.
    if (world.assembler_id != 0 &&
        IntermediateUnits(state.cargo) >= params_.refinery_ship_threshold)
      if (auto d = MakeDeliveringTo(id, state, world, nav, world.assembler_id,
                                    world.factory_pos))
        return *d; // ship all cargo — no only_resource_id filter
    // 2. Craft what we can from our own cargo (Steel/Composite without Silicon).
    if (auto rid = PickRefineryCraft(world, state.cargo, state.energy)) {
      SPDLOG_INFO("commander: refinery {} → Craft recipe {} ({})", id, *rid,
                  config_.craft_recipes[*rid].name);
      IntentCrafting c;
      c.recipe_id = *rid;
      return c;
    }
    // 3. Bank energy for the next craft rather than scan-burning it.
    if (RefineryCraftShouldBank(world, state.cargo, state.energy))
      return IntentIdle{};
    // 4. A refinery spawns ON the assembler's tile. Plain miners deliver to the
    //    NEAREST factory, and ties go to the assembler — so a co-located refinery
    //    never receives raws and starves idle (the bug we diagnosed). Make ONE
    //    decisive move out to the mining demand so miners feed it, then stay put
    //    (no thrashing — that wasted energy in the single-factory runs).
    if (auto dest = RefineryStation(id, state, world, nav)) {
      int e_floor =
          world.config().max_bot_energy * params_.relocate_energy_frac / 100;
      if ((int)state.energy >= e_floor) {
        MovementPlan route = BuildMovementPlan(nav, *dest, world);
        if (!route.empty()) {
          SPDLOG_INFO("commander: refinery {} → Stationing ({},{})", id, dest->x,
                      dest->y);
          IntentRelocating r;
          r.dest = *dest;
          r.route = std::move(route);
          return r;
        }
      }
      return IntentIdle{}; // need to recharge before the one move
    }
    // 5. Stationed and nothing to craft yet — hold position and recharge.
    return IntentIdle{};
  }

  // Where a refinery should sit: out among the mining demand so plain miners
  // (which deliver to the nearest factory) feed it raws. Returns a destination
  // ONLY while the refinery is still hugging the assembler (<=3 tiles); once it
  // has moved clear it returns nullopt so the refinery parks and crafts instead
  // of chasing a jittering centroid every tick.
  std::optional<json::Position> RefineryStation(BotId id, const BotState &state,
                                                World &world,
                                                const Nav &nav) const {
    if (params_.colocate_factories)
      return std::nullopt; // exp8: stay stacked on the assembler — miners
                           // balance-feed both, intermediates transfer instantly
    if (world.assembler_id == 0)
      return std::nullopt;
    auto ait = world.our_bots.find(world.assembler_id);
    if (ait == world.our_bots.end())
      return std::nullopt;
    if (!detail::WithinDist(state.position, ait->second.position, 3))
      return std::nullopt; // already stationed clear of the assembler
    auto c = DemandCentroid(world);
    if (!c)
      c = MinerClusterCentroid(world);
    if (!c)
      return std::nullopt;
    return NearestReachableTo(nav, world, *c);
  }


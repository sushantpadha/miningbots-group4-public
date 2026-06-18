// NOTE: textual fragment #included INSIDE class Commander (see commander.h).
// Pure relocation from the old monolith — no logic change. Swap this file
// to try a different approach for: Crafting scheduler — dependency order, demand-gated

  // ======================================================================
  //  Crafting scheduler — dependency order, demand-gated
  // ======================================================================

  bool FactoryHasInputs(const World &world, const json::CraftRecipe &r) const {
    for (const auto &in : r.inputs)
      if (world.FactoryHolding(in.id) < in.amount)
        return false;
    return true;
  }

  Energy_t FactoryEnergy(const World &world) const {
    return world.our_bots.count(world.factory_id)
               ? world.our_bots.at(world.factory_id).energy
               : 0;
  }

  // kg of `id` to keep back for assembling ONE final good (Rocket Part), so a
  // lower craft (Composite, which eats 2 Steel) can't starve the final assembly.
  int FinalReserve(ResourceId id) const {
    int rid = RecipeIdFor(FinalGoodId());
    if (rid < 0)
      return 0;
    for (const auto &in : config_.craft_recipes[rid].inputs)
      if (in.id == id)
        return in.amount;
    return 0;
  }

  // Would crafting r still leave one final-good assembly's worth of each input?
  // The final good itself is exempt — it is allowed to consume the reserve.
  bool RespectsFinalReserve(const World &world, const json::CraftRecipe &r) const {
    if (IsFinalOutput(r.output_id))
      return true;
    for (const auto &in : r.inputs)
      if (world.FactoryHolding(in.id) - in.amount < FinalReserve(in.id))
        return false;
    return true;
  }

  // Would crafting r leave the PENDING BUILD's bill intact? The rocket-demand
  // craft path (PickCraftRecipe) is driven by NetDemand, which folds in the
  // not-yet-built fleet (e.g. the Advanced Miner's 10 Steel + 10 Composite). But
  // crafting Composite CONSUMES Steel (2 each). On a Copper-tight spawn (Steel is
  // slow — 10 Copper/Steel) every scrap of Steel gets drained into Composite and
  // the 10 Steel the build needs HELD AT ONCE never accumulates, so the Advanced
  // Miner never builds → no Silicon → 0 rockets (a real self-play loss: factory
  // ended with 30 Composite, 7 Steel, adv-miner builds=0). Reserve each build
  // component's required amount before crafting a recipe that eats it. Inert once
  // the fleet is built (PendingBuildTarget == nullopt → always true), which is
  // early in any healthy game.
  bool RespectsBuildReserve(const World &world, const json::CraftRecipe &r) const {
    if (!params_.build_reserve)
      return true;
    auto v = PendingBuildTarget(world);
    if (!v)
      return true; // fleet complete — nothing to reserve for
    const auto &cost = config_.BuildCost(*v);
    for (const auto &in : r.inputs) {
      // Only reserve CRAFTED feedstock (e.g. Steel). Raw build components (e.g. a
      // MiningBot's 50 Vibranium) are mined continuously — reserving them would
      // stall the rocket chain (Circuit/Composite also eat Vib). The trap is
      // specifically a crafted intermediate being drained faster than it banks.
      if (RecipeIdFor(in.id) < 0)
        continue;
      for (const auto &c : cost) {
        if (c.id != in.id)
          continue;
        // The recipe's own output may be a build component too (e.g. Composite);
        // that's fine — we're topping it up. Only guard INPUTS it consumes.
        if (world.FactoryHolding(in.id) - in.amount < c.amount)
          return false;
      }
    }
    return true;
  }

  // The recipe to craft NOW: the highest-tier in-demand product whose inputs are
  // already on hand and that we can pay for. Walking consumer-first pulls Steel
  // through into Composite/Rocket instead of stockpiling it. A recipe whose
  // inputs aren't ready is skipped (a lower tier will produce them); but if the
  // top ready recipe is only blocked on ENERGY we return nullopt rather than
  // burning energy on a cheaper craft — see ShouldBankEnergyForCraft.
  std::optional<int> PickCraftRecipe(const World &world) const {
    if (world.factory_id == 0)
      return std::nullopt;
    Energy_t energy = FactoryEnergy(world);
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (plan_.NetDemand(r.output_id) <= 0)
        continue; // already hold/inflight enough of this output
      if (!FactoryHasInputs(world, r))
        continue; // craft a lower tier first to produce these inputs
      if (!RespectsFinalReserve(world, r))
        continue; // don't cannibalise the Rocket Part's reserve (e.g. Steel)
      if (!RespectsBuildReserve(world, r))
        continue; // don't drain a pending build's components (e.g. Steel→Composite)
      return energy >= r.craft_energy ? std::optional<int>(recipe_id)
                                      : std::nullopt; // else: bank energy
    }
    return std::nullopt;
  }

  // True when the next craft we want is ready except for energy — the factory
  // should idle and recharge rather than scout/relocate (which would burn the
  // energy we're trying to bank for it).
  bool ShouldBankEnergyForCraft(const World &world) const {
    if (world.factory_id == 0)
      return false;
    Energy_t energy = FactoryEnergy(world);
    for (int recipe_id : craft_order_) {
      const json::CraftRecipe &r = config_.craft_recipes[recipe_id];
      if (plan_.NetDemand(r.output_id) <= 0)
        continue;
      if (!FactoryHasInputs(world, r))
        continue;
      if (!RespectsFinalReserve(world, r))
        continue;
      if (!RespectsBuildReserve(world, r))
        continue;
      return energy < r.craft_energy; // top ready recipe blocked only on energy
    }
    return false;
  }

  int RecipeIdFor(ResourceId out) const {
    for (int i = 0; i < (int)config_.craft_recipes.size(); ++i)
      if (config_.craft_recipes[i].output_id == out)
        return i;
    return -1;
  }

  // The variant we are currently saving up to build (first under-target in build
  // order with a published cost), ignoring affordability. While this is set we
  // are in "fleet-building" mode and craft toward ITS bill of materials.
  std::optional<json::Variant> PendingBuildTarget(const World &world) const {
    if (!world.IsRun2())
      return std::nullopt;
    const json::Variant order[] = {json::Variant::kScoutBot,
                                   json::Variant::kMiningBot,
                                   json::Variant::kAdvancedMinerBot};
    const int target[] = {targets_.scouts, targets_.basic_miners,
                          targets_.advanced_miners};
    for (int i = 0; i < 3; ++i) {
      if (world.CountVariant(order[i]) >= target[i])
        continue;
      if (config_.BuildCost(order[i]).empty())
        continue;
      return order[i];
    }
    return std::nullopt;
  }

  // Craft a step toward holding `out`: the deepest craftable prerequisite whose
  // own inputs are already on hand (e.g. to make Composite we may first need to
  // make Steel). Returns the recipe id, or nullopt (and sets `bank` if the step
  // is ready but energy-blocked, or leaves it for a raw we must mine).
  std::optional<int> CraftToProduce(const World &world, ResourceId out,
                                    Energy_t energy, bool &bank,
                                    int depth = 0) const {
    int rid = RecipeIdFor(out);
    if (rid < 0 || depth > 5)
      return std::nullopt; // a raw (mine it) or too deep
    const json::CraftRecipe &r = config_.craft_recipes[rid];
    for (const auto &in : r.inputs)
      if (world.FactoryHolding(in.id) < in.amount)
        if (auto sub = CraftToProduce(world, in.id, energy, bank, depth + 1))
          return sub; // a craftable input is short — make it first
    if (!FactoryHasInputs(world, r))
      return std::nullopt; // still missing a raw input → mining handles it
    if (energy < r.craft_energy) {
      bank = true;
      return std::nullopt;
    }
    return rid;
  }

  // Fleet-building mode: craft toward the pending build's bill of materials so we
  // top up every component it needs (e.g. the Steel an Advanced Miner needs on
  // top of Composite) instead of over-producing one intermediate for far-off
  // Rocket Parts and starving the build. nullopt once the fleet is complete.
  std::optional<int> CraftTowardBuild(const World &world, bool &bank) const {
    auto v = PendingBuildTarget(world);
    if (!v)
      return std::nullopt;
    Energy_t energy = FactoryEnergy(world);
    const auto &cost = config_.BuildCost(*v);
    // ORDER MATTERS. A component that is itself a recipe INPUT to another
    // component in the same bill is "feedstock" (e.g. Steel feeds Composite). It
    // MUST be banked LAST: crafting the consumer (Composite) drains the feedstock
    // (Steel), so topping the feedstock up first just gets it drained again and
    // the build — which needs ALL components on hand AT ONCE — never fires. This
    // was a real self-play loss: a bot oscillated Steel↔Composite and never built
    // its advanced miner (builds=0), stalling the whole rocket chain. So: craft
    // the consumers to target first (pass 0), then the feedstock (pass 1).
    auto is_feedstock = [&](ResourceId cid) {
      for (const auto &other : cost) {
        if (other.id == cid)
          continue;
        int orid = RecipeIdFor(other.id);
        if (orid < 0)
          continue;
        for (const auto &in : config_.craft_recipes[orid].inputs)
          if (in.id == cid)
            return true;
      }
      return false;
    };
    for (int pass = 0; pass < 2; ++pass) {
      bool want_feedstock = (pass == 1);
      for (const auto &c : cost) {
        if (is_feedstock(c.id) != want_feedstock)
          continue;
        if (world.FactoryHolding(c.id) >= c.amount)
          continue; // already hold enough of this component
        if (RecipeIdFor(c.id) < 0)
          continue; // raw component — mining supplies it
        if (auto rid = CraftToProduce(world, c.id, energy, bank))
          return rid;
      }
    }
    return std::nullopt;
  }


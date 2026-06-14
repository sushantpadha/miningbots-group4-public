// NOTE: textual fragment #included INSIDE class Commander (see commander.h).
// Pure relocation from the old monolith — no logic change. Swap this file
// to try a different approach for: Silicon-free recipe predicate + refinery feed raws

  // For a miner/hauler: deliver to the nearest depot — the factory, or a Hauler
  // that has spare capacity (mobile depots). Haulers themselves only home to
  // the factory.
  // Can a refinery craft `out` WITHOUT any Silicon (directly or transitively)?
  // True for Steel and Composite; false for Circuit/Reactor/Rocket. Silicon is
  // the only tier-2 raw, so an input with ResourceTier>=2 disqualifies a recipe.
  bool IsSiliconFreeCraft(const World &world, ResourceId out, int depth = 0) const {
    int rid = RecipeIdFor(out);
    if (rid < 0 || depth > 5)
      return false; // a raw is not a craft
    for (const auto &in : config_.craft_recipes[rid].inputs) {
      if (world.ResourceTier(in.id) >= 2)
        return false; // needs Silicon
      if (RecipeIdFor(in.id) >= 0 && !IsSiliconFreeCraft(world, in.id, depth + 1))
        return false;
    }
    return true;
  }

  // Raw resources a refinery should be fed: the raw inputs of every intermediate
  // it can craft without Silicon (Steel→Granite/Adamantite/Copper, Composite→
  // Vibranium). Silicon-dependent raws (Silicon itself, Unobtanium for Reactor)
  // are NOT here, so they keep flowing to the assembler that crafts those.
  std::unordered_set<ResourceId> RefineryFeedRaws(const World &world) const {
    std::unordered_set<ResourceId> s;
    for (const auto &r : config_.craft_recipes)
      if (IsSiliconFreeCraft(world, r.output_id))
        for (const auto &in : r.inputs)
          if (RecipeIdFor(in.id) < 0)
            s.insert(in.id);
    return s;
  }


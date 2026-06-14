// NOTE: textual fragment #included INSIDE class Commander (see commander.h).
// Pure relocation from the old monolith — no logic change. Swap this file
// to try a different approach for: Mining priority (scarcity/cost-weighted)

  // ======================================================================
  //  Mining priority (scarcity- & cost-weighted, over net demand)
  // ======================================================================

  // Raws this bot's variant is allowed to mine (tier-2 needs can_mine_tier2).
  bool CanMineResource(const World &world, json::Variant v, ResourceId id) const {
    return world.ResourceTier(id) <= 1 || world.CanMineTier2(v);
  }

  std::optional<ResourceId> PriorityResource(const World &world,
                                             const Nav &factory_nav) const {
    std::optional<ResourceId> best;
    double best_risk = -1.0;
    for (ResourceId id : world.tracked_resources) {
      int rem = plan_.NetDemand(id);
      if (rem <= 0)
        continue;
      int reach = KnownReachableMass(id, world, factory_nav);
      double rate_penalty =
          (double)world.MineEnergyOf(id) / std::max(1, world.MineAmountOf(id));
      double risk = ((double)rem / std::max(1, reach)) * rate_penalty;
      if (!best || risk > best_risk) {
        best_risk = risk;
        best = id;
      }
    }
    return best;
  }

  // Raws worth steering miners to: either we can't see enough in the ground for
  // the remaining demand, OR the factory's bin for it is running low. The bin
  // clause keeps EVERY needed input topped up, so crafting never stalls on one
  // depleted input — the rare Unobtanium (1 per Reactor Core) was sitting in 14
  // known tiles while miners kept refilling the already-overstocked Adamantite.
  std::unordered_set<ResourceId> ScarceResources(const World &world,
                                                 const Nav &factory_nav) const {
    std::unordered_set<ResourceId> out;
    for (ResourceId id : world.tracked_resources) {
      int rem = plan_.NetDemand(id);
      if (rem <= 0)
        continue;
      if (KnownReachableMass(id, world, factory_nav) < rem ||
          world.FactoryHolding(id) < params_.factory_raw_buffer)
        out.insert(id);
    }
    return out;
  }


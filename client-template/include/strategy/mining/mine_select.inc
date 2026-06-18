// NOTE: textual fragment #included INSIDE class Commander (see commander.h).
// Pure relocation from the old monolith — no logic change. Swap this file
// to try a different approach for: Mining intent constructors (FindMineTarget/TryMine/TryDig)

  // ======================================================================
  //  Intent constructors
  // ======================================================================

  std::optional<MineTarget>
  FindMineTarget(BotId id, const World &world, const Nav &nav,
                 const std::function<bool(ResourceId)> &pred,
                 bool ignore_demand = false, bool balance = false) const {
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    std::optional<MineTarget> best;
    // Ranking key, lower is better. Default = nearest (distance). In BALANCE mode
    // (stockpile, where there is no demand signal to follow) we instead prefer the
    // reachable raw the factory holds the LEAST of, breaking ties by distance.
    // This stops idle miners ballooning whatever raw is nearest (Copper to 330,
    // Granite to 511, the adv miner's Silicon to 163 were all observed) while
    // other bins — including the binding one — sit empty. Distances are bounded by
    // the reachable nav set, so it never far-thrashes. Scale: 1e6 ⪢ any path.
    double best_key = std::numeric_limits<double>::max();
    for (const auto &[pos, chunks] : world.resource_tiles) {
      if (MineReservedByOther(pos, id))
        continue;
      auto pick = PickResourceOnTile(pos, world, pred, ignore_demand);
      if (!pick)
        continue;
      for (int k = 0; k < 4; ++k) {
        json::Position a{(Kilometer)(pos.x + dx[k]), (Kilometer)(pos.y + dy[k])};
        if (!world.InBounds(a.x, a.y) || !nav.reached(a))
          continue;
        int d = nav.steps_to(a);
        double key = balance
                         ? (double)world.FactoryHolding(pick->first) * 1e6 + d
                         : (double)d;
        if (key < best_key) {
          best_key = key;
          best = MineTarget{pos, a, pick->first, pick->second};
        }
      }
    }
    return best;
  }

  Intent TryMine(BotId id, const BotState &state, World &world, const Nav &nav,
                 const std::function<bool(ResourceId)> &pred,
                 bool ignore_demand = false, bool balance = false) {
    auto t = FindMineTarget(id, world, nav, pred, ignore_demand, balance);
    if (!t)
      return IntentIdle{};
    if (!ReserveMine(t->tile, id))
      return IntentIdle{};

    int mine_dist = world.config().action_mine_max_distance;
    if (detail::WithinDist(state.position, t->tile, mine_dist)) {
      IntentMining m;
      m.tile = t->tile;
      m.resource_id = t->resource_id;
      // Stockpile mode (ignore_demand): mine a full load regardless of the
      // supply-chain cap, so idle miners keep feeding the factories.
      m.need_cap = ignore_demand ? world.CargoCapacity(state.variant)
                                 : plan_.NetDemand(t->resource_id);
      SPDLOG_INFO("commander: bot {} → Mining ({},{}) r={}", id, t->tile.x,
                  t->tile.y, t->resource_id);
      return m;
    }
    MovementPlan route = BuildMovementPlan(nav, t->approach, world);
    if (route.empty()) {
      mine_reservations_.erase(t->tile);
      return IntentIdle{};
    }
    IntentMovingToMine m;
    m.tile = t->tile;
    m.approach = t->approach;
    m.resource_id = t->resource_id;
    m.route = std::move(route);
    SPDLOG_INFO("commander: bot {} → MovingToMine tile({},{}) r={} {} segs", id,
                t->tile.x, t->tile.y, t->resource_id, m.route.segments.size());
    return m;
  }

  // Dig-through: mine the outermost wall on a dig-path to a needed-but-enclosed
  // resource. Reuses MovingToMine/Mining; repeated calls peel the enclosure.
  Intent TryDig(BotId id, const BotState &state, World &world, const Nav &nav,
                const std::function<bool(ResourceId)> &pred) {
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    Nav dignav = Bfs(state.position, world, /*allow_dig=*/true);

    std::optional<json::Position> target;
    int best = std::numeric_limits<int>::max();
    for (const auto &[pos, chunks] : world.resource_tiles) {
      auto pick = PickResourceOnTile(pos, world, pred);
      if (!pick || plan_.NetDemand(pick->first) <= 0)
        continue;
      bool normal = false;
      for (int k = 0; k < 4 && !normal; ++k) {
        json::Position n{(Kilometer)(pos.x + dx[k]), (Kilometer)(pos.y + dy[k])};
        if (world.InBounds(n.x, n.y) && !world.IsBlocked(n) &&
            (n == state.position || nav.reached(n)))
          normal = true;
      }
      if (normal)
        continue; // TryMine handles reachable tiles
      if (!dignav.reached(pos))
        continue;
      int d = dignav.steps_to(pos);
      if (d < best) {
        best = d;
        target = pos;
      }
    }
    if (!target)
      return IntentIdle{};

    std::vector<json::Position> path = ReconstructPath(dignav, *target);
    std::optional<json::Position> wall, approach;
    for (const auto &tile : path) {
      if (!world.IsBlocked(tile) || !world.IsDiggable(tile))
        continue;
      // Skip a wall this bot CANNOT mine: a tier-2 blocker (e.g. Silicon) dug by
      // a non-advanced miner is rejected by the server (kInvalidActionForThisBot
      // Variant) — it wastes the dig and re-stalls the bot. Leave it for an
      // advanced miner / a different escape route.
      auto bchk = world.blockers.find(tile);
      if (bchk != world.blockers.end() &&
          world.ResourceTier(bchk->second.id) >= 2 &&
          !world.CanMineTier2(state.variant))
        continue;
      for (int k = 0; k < 4; ++k) {
        json::Position n{(Kilometer)(tile.x + dx[k]), (Kilometer)(tile.y + dy[k])};
        if (!world.InBounds(n.x, n.y) || world.IsBlocked(n))
          continue;
        if (!(n == state.position || nav.reached(n)))
          continue;
        wall = tile;
        approach = n;
        break;
      }
      if (wall)
        break;
    }
    if (!wall)
      return IntentIdle{};

    auto bit = world.blockers.find(*wall);
    if (bit == world.blockers.end())
      return IntentIdle{};
    json::ResourceChunk blk = bit->second;
    if (!ReserveMine(*wall, id))
      return IntentIdle{};

    int mine_dist = world.config().action_mine_max_distance;
    if (detail::WithinDist(state.position, *wall, mine_dist)) {
      IntentMining m;
      m.tile = *wall;
      m.resource_id = blk.id;
      m.dig = true; // mine the wall to clear it; amount computed by executor
      SPDLOG_INFO("commander: bot {} → Digging ({},{}) r={}", id, wall->x,
                  wall->y, blk.id);
      return m;
    }
    MovementPlan route = BuildMovementPlan(nav, *approach, world);
    if (route.empty()) {
      mine_reservations_.erase(*wall);
      return IntentIdle{};
    }
    IntentMovingToMine m;
    m.tile = *wall;
    m.approach = *approach;
    m.resource_id = blk.id;
    m.route = std::move(route);
    SPDLOG_INFO("commander: bot {} → DigMoveTo wall({},{}) {} segs", id, wall->x,
                wall->y, m.route.segments.size());
    return m;
  }


// NOTE: textual fragment #included INSIDE class Commander (see commander.h).
// Pure relocation from the old monolith — no logic change. Swap this file
// to try a different approach for: Scouting intent constructor (MakeScouting)

  Intent MakeScouting(BotId id, const BotState &state, const World &world,
                      const Nav &nav, bool allow_move = true) {
    auto center_opt = BestScanCenter(id, state, world);
    if (!center_opt)
      return IntentIdle{};
    json::Position center = *center_opt;
    if (!ReserveScan(center, id))
      return IntentIdle{};

    IntentScouting s;
    s.center = center;
    if (world.InScanRange(state.position, center, state.variant)) {
      s.sub = IntentScouting::Sub::Scanning;
      return s;
    }
    if (!allow_move) {
      // Caller wants a scan-in-place only (e.g. a scout holding its buff post);
      // the best center is out of range, so don't roam — release and idle.
      scan_reservations_.erase(center);
      return IntentIdle{};
    }
    std::optional<json::Position> stop;
    int best_dist = std::numeric_limits<int>::max();
    for (const auto &[pos, dist] : nav.dist) {
      if (!world.InScanRange(pos, center, state.variant))
        continue;
      if (dist < best_dist) {
        best_dist = dist;
        stop = pos;
      }
    }
    if (!stop) {
      scan_reservations_.erase(center);
      return IntentIdle{};
    }
    s.route = BuildMovementPlan(nav, *stop, world);
    if (s.route.empty()) {
      scan_reservations_.erase(center);
      return IntentIdle{};
    }
    s.sub = IntentScouting::Sub::Moving;
    return s;
  }


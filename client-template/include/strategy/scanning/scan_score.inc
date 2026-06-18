// NOTE: textual fragment #included INSIDE class Commander (see commander.h).
// Pure relocation from the old monolith — no logic change. Swap this file
// to try a different approach for: Scan scoring (ScarceFrontier/BestScanCenter)

  //  Scan scoring
  // ======================================================================

  std::optional<json::Position> ScarceFrontier(const World &world) const {
    std::optional<ResourceId> scarcest;
    Rarity_t best_rarity = 2.0f;
    for (ResourceId id : world.tracked_resources) {
      if (plan_.NetDemand(id) <= 0)
        continue;
      Rarity_t r = world.Rarity(id);
      if (!scarcest || r < best_rarity) {
        best_rarity = r;
        scarcest = id;
      }
    }
    if (!scarcest)
      return std::nullopt;
    long sx = 0, sy = 0, n = 0;
    for (const auto &[pos, chunks] : world.resource_tiles)
      for (const auto &c : chunks)
        if (c.id == *scarcest && c.amount > 0) {
          sx += pos.x;
          sy += pos.y;
          ++n;
          break;
        }
    if (n == 0)
      return std::nullopt;
    return json::Position{(Kilometer)(sx / n), (Kilometer)(sy / n)};
  }

  std::optional<json::Position> BestScanCenter(BotId id, const BotState &state,
                                               const World &world) const {
    int r = world.ScanRadiusOf(state.variant);
    std::vector<int> xs = AxisCenters(world.max_x(), r);
    std::vector<int> ys = AxisCenters(world.max_y(), r);
    auto frontier = ScarceFrontier(world);
    int diag = std::max(1, (int)world.max_x() + (int)world.max_y());

    std::optional<json::Position> best;
    double best_score = -std::numeric_limits<double>::infinity();
    for (int cx : xs)
      for (int cy : ys) {
        json::Position c{(Kilometer)cx, (Kilometer)cy};
        if (world.ScanUnreachable(c))
          continue; // server rejected this center before — never re-pick it
        int unknown = UnknownCount(c, world, r);
        if (unknown == 0)
          continue;
        double dist = std::hypot((double)cx - state.position.x,
                                 (double)cy - state.position.y);
        double score = unknown - params_.scan_alpha * dist;
        // Cluster-density bonus: prefer unexplored centers near KNOWN resource
        // clusters (more deposits likely nearby) over empty far ground. Reach 2r
        // so a center just OUTSIDE a known cluster still sees it. Only candidates
        // with unknown>0 reach here, so this never re-scans a fully-known cluster.
        score += params_.scan_delta * ResourceDensity(c, world, 2 * r);
        if (MineReservedByOther(c, id) || ScanReservedByOther(c, id))
          score -= params_.scan_beta;
        if (frontier) {
          double fd = std::hypot((double)cx - frontier->x,
                                 (double)cy - frontier->y);
          score += params_.scan_gamma * (1.0 - fd / diag);
        }
        if (score > best_score) {
          best_score = score;
          best = c;
        }
      }
    return best;
  }


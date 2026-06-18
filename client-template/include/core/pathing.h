#pragma once

// Pathing: 8-connected BFS over the grid + segment decomposition into
// Move-action waypoints. Stateless; everything is passed in.
//
// BFS treats unknown tiles as walkable (optimistic frontier routing).
// Walls = known non-traversable ∪ world.blocked ∪ optional extra_walls
// (e.g., other miners' reserved mine targets).
//
// Segment decomposition: each segment endpoint is the farthest node on
// the BFS path whose Bresenham line from the segment start is fully
// clear of walls. If a line crosses any tile with unknown traversability,
// the segment's Chebyshev length is capped at kMaxUnknownHop so a wrong
// frontier guess can only burn that many moves before we replan.

#include "json/position.h"
#include "world.h"

#include <algorithm>
#include <cstdlib>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace miningbots::client {

inline constexpr int kMaxUnknownHop = 3;

struct Nav {
  json::Position start{0, 0};
  std::unordered_map<json::Position, json::Position> came_from;
  std::unordered_map<json::Position, int> dist;

  bool reached(json::Position p) const {
    return p == start || came_from.count(p);
  }
  int steps_to(json::Position p) const {
    auto it = dist.find(p);
    return it == dist.end() ? -1 : it->second;
  }
};

struct MovementPlan {
  json::Position plan_start{0, 0}; // bot position when plan was built
  std::vector<json::Position> segments;
  size_t next_segment_idx{0};

  bool empty() const { return segments.empty(); }
  bool complete() const { return next_segment_idx >= segments.size(); }
  json::Position next() const { return segments[next_segment_idx]; }
  json::Position destination() const { return segments.back(); }

  // Start tile of the segment currently executing (accurate even when
  // state.position is stale after a mid-move cancellation).
  json::Position current_segment_start() const {
    return next_segment_idx == 0 ? plan_start : segments[next_segment_idx - 1];
  }
};

// allow_dig: treat known blocked-but-mineable tiles as passable (dig-through
// routing). The first such tile on a reconstructed path is what the commander
// mines to open an enclosure. Map boundaries are never passable.
// conservative: treat unknown tiles as blocked (only route through known
// traversable terrain). Use as a first pass; fall back to optimistic if no
// path found. Prevents bots from speculatively routing into unmapped walls.
inline Nav Bfs(json::Position start, const World &world, bool allow_dig = false,
               const std::unordered_set<json::Position> *extra_walls = nullptr,
               bool conservative = false) {
  Nav nav;
  nav.start = start;
  nav.dist[start] = 0;
  std::vector<json::Position> frontier{start};
  auto walkable = [&](json::Position p) -> bool {
    if (!world.InBounds(p.x, p.y))
      return false;
    if (extra_walls && extra_walls->count(p))
      return false;
    if (world.IsBlocked(p))
      return allow_dig && world.IsDiggable(p);
    if (conservative && !world.IsKnown(p))
      return false; // don't speculatively route through unmapped tiles
    return true;
  };
  while (!frontier.empty()) {
    std::vector<json::Position> next;
    for (json::Position c : frontier) {
      int cd = nav.dist[c];
      for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy) {
          if (dx == 0 && dy == 0)
            continue;
          json::Position n{(Kilometer)(c.x + dx), (Kilometer)(c.y + dy)};
          if (!walkable(n) || nav.dist.count(n))
            continue;
          nav.dist[n] = cd + 1;
          nav.came_from[n] = c;
          next.push_back(n);
        }
    }
    frontier.swap(next);
  }
  return nav;
}

// Two-pass BFS: conservative (known terrain only) first, optimistic fallback.
// Call sites use this instead of raw Bfs() so bots don't speculatively path
// through unknown walls unless there is truly no known-terrain route.
inline Nav BfsTwoPass(json::Position start, const World &world,
                      bool allow_dig = false,
                      const std::unordered_set<json::Position> *extra_walls = nullptr) {
  Nav conservative = Bfs(start, world, allow_dig, extra_walls, /*conservative=*/true);
  // If any non-start tile was reached the conservative route is usable.
  if (conservative.dist.size() > 1)
    return conservative;
  return Bfs(start, world, allow_dig, extra_walls, /*conservative=*/false);
}

// 8-connected Bresenham line from `from` to `to`, excluding `from`.
inline std::vector<json::Position> BresenhamLine(json::Position from,
                                                 json::Position to) {
  std::vector<json::Position> pts;
  int x0 = from.x, y0 = from.y, x1 = to.x, y1 = to.y;
  int dx = std::abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
  int dy = -std::abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  while (true) {
    if (!(x0 == from.x && y0 == from.y))
      pts.push_back({(Kilometer)x0, (Kilometer)y0});
    if (x0 == x1 && y0 == y1)
      break;
    int e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
  return pts;
}

// Reconstructed BFS path from start to goal: ordered list of tiles to
// traverse, excluding the start, including the goal. Empty if goal is
// unreachable or equals start.
inline std::vector<json::Position>
ReconstructPath(const Nav &nav, json::Position goal) {
  std::vector<json::Position> path;
  if (goal == nav.start || !nav.reached(goal))
    return path;
  for (json::Position p = goal; !(p == nav.start);) {
    path.push_back(p);
    auto it = nav.came_from.find(p);
    if (it == nav.came_from.end()) {
      path.clear();
      return path;
    }
    p = it->second;
  }
  std::reverse(path.begin(), path.end());
  return path;
}

inline MovementPlan BuildMovementPlan(const Nav &nav, json::Position goal,
                                      const World &world) {
  MovementPlan plan;
  plan.plan_start = nav.start;
  std::vector<json::Position> path = ReconstructPath(nav, goal);
  if (path.empty())
    return plan;

  json::Position seg_start = nav.start;
  size_t i = 0;
  while (i < path.size()) {
    size_t best_idx = i;
    bool first_step_ok = false;
    // Greedy: pick the farthest j whose straight line from seg_start is clear.
    // We do NOT break on first failure; a different j may produce a different
    // Bresenham line that avoids the obstacle.
    for (size_t j = i; j < path.size(); ++j) {
      const json::Position &candidate = path[j];
      std::vector<json::Position> line = BresenhamLine(seg_start, candidate);
      bool blocked_in_line = false;
      bool crosses_unknown = false;
      for (const json::Position &p : line) {
        if (!world.InBounds(p.x, p.y) || world.IsBlocked(p)) {
          blocked_in_line = true;
          break;
        }
        if (!world.IsKnown(p))
          crosses_unknown = true;
      }
      if (blocked_in_line)
        continue;
      if (crosses_unknown) {
        int cheb = std::max(std::abs((int)candidate.x - (int)seg_start.x),
                            std::abs((int)candidate.y - (int)seg_start.y));
        if (cheb > kMaxUnknownHop)
          continue;
      }
      best_idx = j;
      first_step_ok = true;
    }
    if (!first_step_ok) {
      // Can't even take one BFS step in a straight line — should be rare
      // (means path[i] itself is blocked). Bail to avoid an infinite loop.
      plan.segments.clear();
      return plan;
    }
    plan.segments.push_back(path[best_idx]);
    seg_start = path[best_idx];
    i = best_idx + 1;
  }
  return plan;
}

} // namespace miningbots::client

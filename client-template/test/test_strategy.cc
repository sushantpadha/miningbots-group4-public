// Unit tests for the pure strategy modules (DESIGN v3 §11).
//
// These cover world ingestion (flat grid, job-status retention) and pathing
// (BFS, Bresenham, segment decomposition + unknown-hop cap) — the lowest-level,
// highest-risk code, and our only validation while the servers are down.
//
// Commander / intent logic needs a Bot network test-double; that is a separate
// follow-up (see task list) so these tests stay free of any network linkage.

#include "pathing.h"
#include "world.h"

#include <gtest/gtest.h>

using namespace miningbots;
using miningbots::client::Bfs;
using miningbots::client::BresenhamLine;
using miningbots::client::BuildMovementPlan;
using miningbots::client::kMaxUnknownHop;
using miningbots::client::MovementPlan;
using miningbots::client::Nav;
using miningbots::client::ReconstructPath;
using miningbots::client::World;
using P = miningbots::json::Position;

namespace {

json::MapConfig MakeConfig(int w, int h) {
  json::MapConfig c;
  c.max_x = (Kilometer)w;
  c.max_y = (Kilometer)h;
  // terrain 0 = cheap (40), terrain 1 = expensive (120); max move energy = 120.
  c.terrain_configs = {{"grass", 100000, 40}, {"mtn", 100000, 120}};
  // resource id 1 is the only needed resource (rarity 0.2).
  c.resource_configs = {{"r0", 100000, 200, 20, 0.7f},
                        {"r1", 100000, 200, 20, 0.2f}};
  c.win_condition = {{.id = 1, .amount = 100}};
  return c;
}

json::LandUpdate Land(int x, int y, TerrainId t, bool traversable,
                      std::vector<json::ResourceChunk> res = {}) {
  json::LandUpdate l;
  l.position = {(Kilometer)x, (Kilometer)y};
  l.terrain_id = t;
  l.is_traversable = traversable;
  l.resources = std::move(res);
  return l;
}

// Reveal a fully-traversable terrain-0 w*h grid.
void RevealAll(World &world, int w, int h) {
  json::Update u;
  u.player_id = 7;
  for (int x = 0; x < w; ++x)
    for (int y = 0; y < h; ++y)
      u.land_updates.push_back(Land(x, y, 0, true));
  world.Ingest(u);
}

} // namespace

// ---------------------------------------------------------------- world ----

TEST(World, IngestRevealsTraversableAndTerrain) {
  World w(MakeConfig(10, 10));
  json::Update u;
  u.player_id = 1;
  u.land_updates = {Land(2, 3, 1, true), Land(4, 4, 0, false)};
  w.Ingest(u);

  EXPECT_TRUE(w.IsKnown({2, 3}));
  EXPECT_FALSE(w.IsKnown({9, 9}));
  EXPECT_FALSE(w.IsBlocked({2, 3}));     // known + traversable
  EXPECT_TRUE(w.IsBlocked({4, 4}));      // known + non-traversable
  EXPECT_TRUE(w.IsBlocked({-1, 0}));     // out of bounds reads as wall
  EXPECT_EQ(w.NextStepMoveEnergy({2, 3}), 120); // terrain 1
  EXPECT_EQ(w.NextStepMoveEnergy({4, 4}), 40);  // terrain 0
  EXPECT_EQ(w.NextStepMoveEnergy({9, 9}), 120); // unknown → map max
}

TEST(World, ResourceAccountingAndErase) {
  World w(MakeConfig(10, 10));
  json::Update u;
  u.player_id = 1;
  // A resource tile is non-traversable until mined empty.
  u.land_updates = {Land(3, 3, 0, false, {{.id = 1, .amount = 50}}),
                    // resource id 2 is not in the win condition → ignored.
                    Land(5, 5, 0, false, {{.id = 2, .amount = 99}})};
  w.Ingest(u);

  EXPECT_EQ(w.Remaining(1), 100);
  EXPECT_EQ(w.KnownMass(1), 50);
  EXPECT_TRUE(w.IsBlocked({3, 3}));
  EXPECT_EQ(w.resource_tiles.count({3, 3}), 1u);
  EXPECT_EQ(w.resource_tiles.count({5, 5}), 0u); // not needed → not tracked

  // Mining it empty: server reports traversable + no resources.
  json::Update u2;
  u2.player_id = 1;
  u2.land_updates = {Land(3, 3, 0, true)};
  w.Ingest(u2);
  EXPECT_EQ(w.resource_tiles.count({3, 3}), 0u);
  EXPECT_FALSE(w.IsBlocked({3, 3}));
  EXPECT_EQ(w.KnownMass(1), 0);
}

TEST(World, FactoryHoldingReducesRemaining) {
  World w(MakeConfig(10, 10));
  json::Update u;
  u.player_id = 1;
  json::BotUpdate f;
  f.id = 50;
  f.player_id = 1;
  f.position = {1, 1};
  f.variant = json::Variant::kFactoryBot;
  f.current_energy = 1000;
  f.current_job_id = 0;
  f.cargo = {{.id = 1, .amount = 30}};
  u.bot_updates = {f};
  w.Ingest(u);
  EXPECT_EQ(w.factory_id, 50u);
  EXPECT_EQ(w.FactoryHolding(1), 30);
  EXPECT_EQ(w.Remaining(1), 70);
}

TEST(World, IngestJobsKeepsFirstTerminalStatus) {
  World w(MakeConfig(10, 10));
  json::Update u1;
  u1.player_id = 1;
  json::JobUpdate j;
  j.id = 5;
  j.action = json::kMove;
  j.status = json::JobStatus::kCancelledPathBlocked;
  u1.job_updates = {j};
  w.Ingest(u1);

  // Server later sends a trailing kCompleted for the same job id.
  json::Update u2;
  u2.player_id = 1;
  json::JobUpdate j2 = j;
  j2.status = json::JobStatus::kCompleted;
  u2.job_updates = {j2};
  w.Ingest(u2);

  ASSERT_EQ(w.jobs.count(5), 1u);
  EXPECT_EQ(w.jobs[5].status, json::JobStatus::kCancelledPathBlocked);
}

// -------------------------------------------------------------- pathing ----

TEST(Pathing, BfsDiagonalDistance) {
  World w(MakeConfig(5, 5));
  RevealAll(w, 5, 5);
  Nav nav = Bfs({0, 0}, w);
  EXPECT_TRUE(nav.reached({4, 4}));
  EXPECT_EQ(nav.steps_to({4, 4}), 4); // 8-connected
  EXPECT_EQ(nav.steps_to({0, 3}), 3);
}

TEST(Pathing, BfsBlockedByWall) {
  World w(MakeConfig(5, 5));
  RevealAll(w, 5, 5);
  // Full vertical wall at x=2 isolates the right half.
  json::Update u;
  u.player_id = 1;
  for (int y = 0; y < 5; ++y)
    u.land_updates.push_back(Land(2, y, 0, false));
  w.Ingest(u);

  Nav nav = Bfs({0, 0}, w);
  EXPECT_TRUE(nav.reached({1, 4}));
  EXPECT_FALSE(nav.reached({4, 4}));
}

TEST(Pathing, BresenhamExcludesStartIncludesEnd) {
  auto line = BresenhamLine({0, 0}, {3, 0});
  ASSERT_EQ(line.size(), 3u);
  EXPECT_TRUE((line[0] == P{1, 0}));
  EXPECT_TRUE((line[2] == P{3, 0}));
  // First step is the wall-inference tile (T4).
  auto diag = BresenhamLine({5, 5}, {8, 8});
  EXPECT_TRUE((diag.front() == P{6, 6}));
}

TEST(Pathing, SegmentCollapsesOnClearLine) {
  World w(MakeConfig(5, 5));
  RevealAll(w, 5, 5);
  Nav nav = Bfs({0, 0}, w);
  MovementPlan plan = BuildMovementPlan(nav, {4, 4}, w);
  ASSERT_FALSE(plan.empty());
  // A clear known diagonal collapses to a single segment ending at the goal.
  EXPECT_EQ(plan.segments.size(), 1u);
  EXPECT_TRUE((plan.segments.back() == P{4, 4}));
}

TEST(Pathing, UnknownHopCapsSegmentLength) {
  World w(MakeConfig(12, 3));
  // Reveal only the two endpoints' columns; the middle stays unknown.
  json::Update u;
  u.player_id = 1;
  u.land_updates = {Land(0, 0, 0, true), Land(11, 0, 0, true)};
  w.Ingest(u);

  Nav nav = Bfs({0, 0}, w); // unknown tiles are walkable
  ASSERT_TRUE(nav.reached({11, 0}));
  MovementPlan plan = BuildMovementPlan(nav, {11, 0}, w);
  ASSERT_FALSE(plan.empty());
  // The first segment crosses unknown, so it is capped at kMaxUnknownHop.
  int cheb = std::max(std::abs((int)plan.segments[0].x),
                      std::abs((int)plan.segments[0].y));
  EXPECT_LE(cheb, kMaxUnknownHop);
}

TEST(Pathing, DigBfsReachesEnclosedResource) {
  World w(MakeConfig(7, 7));
  RevealAll(w, 7, 7); // all traversable first
  // Wall a needed resource at (3,3) behind a granite ring.
  json::Update u;
  u.player_id = 1;
  u.land_updates.push_back(Land(3, 3, 0, false, {{.id = 1, .amount = 50}}));
  for (int dx = -1; dx <= 1; ++dx)
    for (int dy = -1; dy <= 1; ++dy)
      if (dx || dy)
        u.land_updates.push_back(Land(3 + dx, 3 + dy, 0, false,
                                      {{.id = 0, .amount = 100}}));
  w.Ingest(u);

  EXPECT_FALSE(Bfs({0, 0}, w).reached({3, 3}));        // normal: walled off
  EXPECT_TRUE(Bfs({0, 0}, w, /*allow_dig=*/true).reached({3, 3})); // dig: reachable
}

TEST(Pathing, UnreachableGoalGivesEmptyPlan) {
  World w(MakeConfig(5, 5));
  RevealAll(w, 5, 5);
  for (int y = 0; y < 5; ++y) {
    json::Update u;
    u.player_id = 1;
    u.land_updates = {Land(2, y, 0, false)};
    w.Ingest(u);
  }
  Nav nav = Bfs({0, 0}, w);
  EXPECT_TRUE(ReconstructPath(nav, {4, 4}).empty());
  EXPECT_TRUE(BuildMovementPlan(nav, {4, 4}, w).empty());
}

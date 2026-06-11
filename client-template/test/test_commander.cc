// Unit tests for the commander's decision logic and the intent Step machine
// (DESIGN v3 §3–§7). Network-free: ExecuteIntent is templated on the actor, so
// we drive it with a header-only MockBot, and a friend CommanderPeer reaches
// the commander's private decision methods.

#include "commander.h"

#include <gtest/gtest.h>

using namespace miningbots;
using miningbots::client::Bfs;
using miningbots::client::Commander;
using miningbots::client::ExecuteIntent;
using miningbots::client::Intent;
using miningbots::client::IntentBuildingBot;
using miningbots::client::IntentDelivering;
using miningbots::client::IntentIdle;
using miningbots::client::IntentMining;
using miningbots::client::IntentMovingToMine;
using miningbots::client::IntentScouting;
using miningbots::client::Nav;
using miningbots::client::Step;
using miningbots::client::World;
using BotState = miningbots::client::BotState;
using P = miningbots::json::Position;

// ----------------------------------------------------------- test doubles --

// Records the actions issued and returns a canned response, like a successful
// (or, when configured, rejected) server reply.
struct MockBot {
  BotId bot_id_{0};
  std::vector<std::string> calls;
  std::string move_response{"{\"job_id\":7}"};
  std::string mine_response{"{\"job_id\":7}"};

  std::string Move(Kilometer x, Kilometer y) {
    calls.push_back("move " + std::to_string(x) + "," + std::to_string(y));
    return move_response;
  }
  std::string Scan(Kilometer x, Kilometer y) {
    calls.push_back("scan " + std::to_string(x) + "," + std::to_string(y));
    return "{\"job_id\":7}";
  }
  std::string Mine(Kilometer x, Kilometer y, ResourceId r, Kilogram a) {
    calls.push_back("mine " + std::to_string(x) + "," + std::to_string(y) +
                    " r" + std::to_string(r) + " a" + std::to_string(a));
    return mine_response;
  }
  std::string Transfer(BotId, Kilometer, Kilometer, ResourceId r, Kilogram a) {
    calls.push_back("xfer r" + std::to_string(r) + " a" + std::to_string(a));
    return "{\"job_id\":7}";
  }
  std::string BuildBot() {
    calls.push_back("build");
    return "{\"job_id\":7}";
  }
};

// Friend peer exposing the commander's private decision methods.
namespace miningbots::client {
struct CommanderPeer {
  static Commander::Mode DeriveMode(Commander &c, const World &w,
                                    const Nav &nav) {
    return c.DeriveMode(w, nav);
  }
  static std::optional<ResourceId> PriorityResource(Commander &c,
                                                    const World &w,
                                                    const Nav &nav) {
    return c.PriorityResource(w, nav);
  }
  static int KnownReachableMass(Commander &c, ResourceId id, const World &w,
                                const Nav &nav) {
    return c.KnownReachableMass(id, w, nav);
  }
  static std::vector<int> AxisCenters(Commander &c, int extent, int radius) {
    return c.AxisCenters(extent, radius);
  }
  static std::optional<P> BestScanCenter(Commander &c, BotId id,
                                         const BotState &st, const World &w) {
    return c.BestScanCenter(id, st, w);
  }
  static bool BuildTriggerFires(Commander &c, const World &w,
                                Commander::Mode mode, const Nav &nav) {
    return c.BuildTriggerFires(w, mode, nav);
  }
  static Intent TryDig(Commander &c, BotId id, const BotState &st, World &w,
                       const Nav &nav) {
    return c.TryDig(id, st, w, nav, [](ResourceId) { return true; });
  }
  static Intent TryMine(Commander &c, BotId id, const BotState &st, World &w,
                        const Nav &nav) {
    return c.TryMine(id, st, w, nav, [](ResourceId) { return true; });
  }
  static Intent PickMinerGoal(Commander &c, BotId id, const BotState &st,
                              World &w, Commander::Mode mode, const Nav &fnav) {
    return c.PickMinerGoal(id, st, w, mode, fnav);
  }
  static void Reserve(Commander &c, P p, BotId id) { c.ReserveMine(p, id); }
  static void SetIntent(Commander &c, BotId id, Intent i) {
    c.intents_[id] = std::move(i);
  }
  static void Prune(Commander &c, const World &w) {
    c.PruneStaleMineReservations(w);
  }
  static size_t MineReservationCount(Commander &c) {
    return c.mine_reservations_.size();
  }
};
} // namespace miningbots::client
using miningbots::client::CommanderPeer;

// ------------------------------------------------------------- fixtures ----

namespace {

json::MapConfig MakeConfig(int w, int h,
                           std::vector<json::ResourceChunk> quota) {
  json::MapConfig c;
  c.max_x = (Kilometer)w;
  c.max_y = (Kilometer)h;
  c.terrain_configs = {{"grass", 200000, 40}, {"mtn", 200000, 120}};
  c.resource_configs = {{"granite", 400000, 200, 20, 0.7f},
                        {"vib", 400000, 200, 20, 0.2f},
                        {"unob", 400000, 200, 20, 0.1f}};
  c.action_scan_radius = 2;        // competition value
  c.action_scan_max_distance = 10; // competition value
  c.win_condition = std::move(quota);
  c.action_buildbot_resource_cost = {
      {json::Variant::kMiningBot, {{.id = 1, .amount = 50}}}};
  return c;
}

// Reveal only a square patch around the factory, leaving the rest unknown (so
// useful scan centers still exist) — needed to exercise Survey/Snowball modes.
World MakeWorldPartial(const json::MapConfig &cfg, P fpos, int patch,
                       const std::vector<json::LandUpdate> &extra = {}) {
  World w(cfg);
  json::Update u;
  u.player_id = 1;
  for (int x = fpos.x - patch; x <= fpos.x + patch; ++x)
    for (int y = fpos.y - patch; y <= fpos.y + patch; ++y)
      if (x >= 0 && x < cfg.max_x && y >= 0 && y < cfg.max_y) {
        json::LandUpdate l;
        l.position = {(Kilometer)x, (Kilometer)y};
        l.terrain_id = 0;
        l.is_traversable = true;
        u.land_updates.push_back(l);
      }
  json::BotUpdate f;
  f.id = 1;
  f.player_id = 1;
  f.position = fpos;
  f.variant = json::Variant::kFactoryBot;
  f.current_energy = 1000;
  f.current_job_id = 0;
  u.bot_updates = {f};
  for (const auto &l : extra)
    u.land_updates.push_back(l);
  w.Ingest(u);
  return w;
}

json::LandUpdate Land(int x, int y, bool trav,
                      std::vector<json::ResourceChunk> res = {}) {
  json::LandUpdate l;
  l.position = {(Kilometer)x, (Kilometer)y};
  l.terrain_id = 0;
  l.is_traversable = trav;
  l.resources = std::move(res);
  return l;
}

void RevealAll(World &w, int wd, int ht) {
  json::Update u;
  u.player_id = 1;
  for (int x = 0; x < wd; ++x)
    for (int y = 0; y < ht; ++y)
      u.land_updates.push_back(Land(x, y, true));
  w.Ingest(u);
}

// World with a revealed grid + a factory at fpos; resources optional.
World MakeWorld(const json::MapConfig &cfg, P fpos,
                const std::vector<json::LandUpdate> &extra = {}) {
  World w(cfg);
  RevealAll(w, cfg.max_x, cfg.max_y);
  json::Update u;
  u.player_id = 1;
  json::BotUpdate f;
  f.id = 1;
  f.player_id = 1;
  f.position = fpos;
  f.variant = json::Variant::kFactoryBot;
  f.current_energy = 1000;
  f.current_job_id = 0;
  u.bot_updates = {f};
  u.land_updates = extra;
  w.Ingest(u);
  return w;
}

} // namespace

// --------------------------------------------------------- AxisCenters -----

TEST(CommanderLogic, AxisCentersTileAndSnap) {
  Commander c(MakeConfig(30, 30, {{.id = 1, .amount = 100}}));
  auto xs = CommanderPeer::AxisCenters(c, 30, 2);
  EXPECT_EQ(xs, (std::vector<int>{2, 7, 12, 17, 22, 27}));
  auto small = CommanderPeer::AxisCenters(c, 10, 2);
  EXPECT_EQ(small, (std::vector<int>{2, 7}));
}

// --------------------------------------------------------- DeriveMode ------

TEST(CommanderLogic, DeriveModeSurveyWhenNothingReachable) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  // Local patch revealed (no resources), rest of the map unknown → useful
  // scan centers exist and nothing is reachable → Survey.
  World w = MakeWorldPartial(cfg, {15, 15}, 3);
  Nav fn = Bfs(w.factory_pos, w);
  EXPECT_EQ(CommanderPeer::DeriveMode(c, w, fn), Commander::Mode::Survey);
}

TEST(CommanderLogic, DeriveModeHarvestWhenAmpleReachable) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  // 120 >= 100 * 1.1 → ample.
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 13, false, {{.id = 1, .amount = 120}})});
  Nav fn = Bfs(w.factory_pos, w);
  EXPECT_EQ(CommanderPeer::DeriveMode(c, w, fn), Commander::Mode::Harvest);
}

TEST(CommanderLogic, DeriveModeSnowballWhenSomeButNotEnough) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  // Some reachable mass (50 < 110 safety target) + unknown elsewhere → Snowball.
  World w = MakeWorldPartial(cfg, {15, 15}, 3,
                             {Land(15, 13, false, {{.id = 1, .amount = 50}})});
  Nav fn = Bfs(w.factory_pos, w);
  EXPECT_EQ(CommanderPeer::DeriveMode(c, w, fn), Commander::Mode::Snowball);
}

TEST(CommanderLogic, KnownReachableMassIgnoresWalledOffResource) {
  auto cfg = MakeConfig(8, 8, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w(cfg);
  RevealAll(w, 8, 8);
  // Wall off column x=4 entirely, put the factory left and resource right.
  json::Update u;
  u.player_id = 1;
  for (int y = 0; y < 8; ++y)
    u.land_updates.push_back(Land(4, y, false));
  u.land_updates.push_back(Land(6, 6, false, {{.id = 1, .amount = 80}}));
  json::BotUpdate f;
  f.id = 1;
  f.player_id = 1;
  f.position = {1, 1};
  f.variant = json::Variant::kFactoryBot;
  f.current_energy = 1000;
  f.current_job_id = 0;
  u.bot_updates = {f};
  w.Ingest(u);

  Nav fn = Bfs(w.factory_pos, w);
  EXPECT_EQ(w.KnownMass(1), 80);                          // it is known…
  EXPECT_EQ(CommanderPeer::KnownReachableMass(c, 1, w, fn), 0); // …but unreachable
}

// ------------------------------------------------------ PriorityResource ---

TEST(CommanderLogic, PriorityPicksHigherCompletionRisk) {
  // id1: rem 100, reach 100 → ratio 1.  id2: rem 40, reach 10 → ratio 4.
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}, {.id = 2, .amount = 40}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 13, false, {{.id = 1, .amount = 100}}),
                       Land(17, 15, false, {{.id = 2, .amount = 10}})});
  Nav fn = Bfs(w.factory_pos, w);
  auto pri = CommanderPeer::PriorityResource(c, w, fn);
  ASSERT_TRUE(pri.has_value());
  EXPECT_EQ(*pri, 2); // the under-supplied resource is more urgent
}

// --------------------------------------------------------- MineWant -------
// The mine amount computed at issue time (commit-and-wait): reserve the return
// trip, cap by quota room, mine ≥1 interval when affordable.

TEST(MineWant, ReservesReturnTripByDistance) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 1000}});
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 14, false, {{.id = 1, .amount = 1000}}),
                       Land(2, 2, false, {{.id = 1, .amount = 1000}})});
  BotState st;
  st.energy = 1000;
  int near = miningbots::client::detail::MineWant(st, w, {15, 14}, 1, /*dig=*/false); // by factory
  int far = miningbots::client::detail::MineWant(st, w, {2, 2}, 1, /*dig=*/false);    // far away
  EXPECT_GT(near, far);
  EXPECT_GT(near, 0);
}

TEST(MineWant, CapsAtQuotaRoom) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 30}});
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 14, false, {{.id = 1, .amount = 1000}})});
  BotState st;
  st.energy = 1000;
  EXPECT_EQ(miningbots::client::detail::MineWant(st, w, {15, 14}, 1, false), 30);
}

TEST(MineWant, MakesProgressWhenLowEnergy) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 1000}});
  World w = MakeWorld(cfg, {15, 15},
                      {Land(2, 2, false, {{.id = 1, .amount = 1000}})});
  BotState st;
  st.energy = 250; // below a far return reserve, but ≥ one interval (200)
  EXPECT_EQ(miningbots::client::detail::MineWant(st, w, {2, 2}, 1, false), 20); // one interval
}

// --------------------------------------------------------- BuildTrigger ----

TEST(CommanderLogic, BuildTriggerSuppressedInHarvest) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 400}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15});
  w.factory_cargo = {{.id = 1, .amount = 200}};
  Nav fn = Bfs(w.factory_pos, w);
  EXPECT_FALSE(CommanderPeer::BuildTriggerFires(c, w, Commander::Mode::Harvest, fn));
}

TEST(CommanderLogic, BuildTriggerNeedsCostPlusMargin) {
  // Quota nearly met: holds the 50 cost, but Remaining (20) is not greater than
  // cost(50) + margin(50) — so building would eat into the win and is blocked.
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 80}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15});
  Nav fn = Bfs(w.factory_pos, w);
  w.factory_cargo = {{.id = 1, .amount = 60}}; // Remaining(1) = 20
  EXPECT_FALSE(CommanderPeer::BuildTriggerFires(c, w, Commander::Mode::Snowball, fn));
}

// ------------------------------------------------------- BestScanCenter ----

TEST(CommanderLogic, BestScanCenterNoneWhenFullyKnown) {
  auto cfg = MakeConfig(10, 10, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {5, 5}); // RevealAll → everything known
  BotState st;
  st.position = {0, 0};
  EXPECT_FALSE(CommanderPeer::BestScanCenter(c, 2, st, w).has_value());
}

TEST(CommanderLogic, BestScanCenterPrefersNearerUnknown) {
  auto cfg = MakeConfig(10, 10, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w(cfg); // nothing revealed → all centers cover unknown
  BotState st;
  st.position = {0, 0}; // nearest center is (2,2)
  auto center = CommanderPeer::BestScanCenter(c, 2, st, w);
  ASSERT_TRUE(center.has_value());
  EXPECT_TRUE((*center == P{2, 2}));
}

// ----------------------------------------------- reservation prune (A4) ----

TEST(CommanderLogic, PruneReleasesReservationWhenOwnerNotMining) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15},
                      {Land(10, 10, false, {{.id = 1, .amount = 50}})});

  CommanderPeer::Reserve(c, {10, 10}, 2);
  IntentMining m;
  m.tile = {10, 10};
  m.resource_id = 1;
  CommanderPeer::SetIntent(c, 2, m);
  CommanderPeer::Prune(c, w);
  EXPECT_EQ(CommanderPeer::MineReservationCount(c), 1u); // live owner → kept

  CommanderPeer::SetIntent(c, 2, IntentIdle{});
  CommanderPeer::Prune(c, w);
  EXPECT_EQ(CommanderPeer::MineReservationCount(c), 0u); // no owner → released
}

// ------------------------------------------------ intent Step machine ------

TEST(IntentMachine, ScoutingScansInRangeThenDone) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15});
  MockBot bot;
  BotState st;
  st.position = {15, 15};
  st.energy = 1000;

  IntentScouting sc;
  sc.center = {15, 15}; // already in range
  Intent intent = sc;

  Step s1 = ExecuteIntent(intent, st, bot, w);
  EXPECT_EQ(s1, Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
  EXPECT_EQ(bot.calls[0], "scan 15,15");

  Step s2 = ExecuteIntent(intent, st, bot, w);
  EXPECT_EQ(s2, Step::Done); // scan already issued
}

TEST(IntentMachine, MiningEmptyTileTerminatesWithoutAction) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15}); // no resource tiles
  MockBot bot;
  BotState st;
  st.position = {15, 15};
  st.energy = 1000;

  IntentMining m;
  m.tile = {10, 10};
  m.resource_id = 1;
  Intent intent = m;

  Step s = ExecuteIntent(intent, st, bot, w);
  EXPECT_EQ(s, Step::Done);
  EXPECT_TRUE(bot.calls.empty());
}

TEST(IntentMachine, MiningIssuesThenDone) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15},
                      {Land(10, 10, false, {{.id = 1, .amount = 50}})});
  MockBot bot;
  BotState st;
  st.position = {10, 11};
  st.energy = 1000;

  IntentMining m;
  m.tile = {10, 10};
  m.resource_id = 1;
  Intent intent = m;

  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
  // Amount is computed from energy/distance now; just confirm tile+resource.
  EXPECT_TRUE(bot.calls[0].starts_with("mine 10,10 r1 a"));
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Done);
}

TEST(IntentMachine, MiningWaitsWhenLowEnergy) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15},
                      {Land(10, 10, false, {{.id = 1, .amount = 50}})});
  MockBot bot;
  BotState st;
  st.position = {10, 11};
  st.energy = 100; // < mine_energy_per_interval (200)

  IntentMining m;
  m.tile = {10, 10};
  m.resource_id = 1;
  Intent intent = m;

  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Waiting);
  EXPECT_TRUE(bot.calls.empty());
}

TEST(IntentMachine, DeliveringAdjacentTransfersNeededCargo) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15});
  MockBot bot;
  BotState st;
  st.position = {15, 16}; // adjacent to factory
  st.energy = 1000;
  st.cargo = {{.id = 1, .amount = 50}};

  IntentDelivering d;
  d.factory_id = 1;
  d.factory_pos = {15, 15};
  d.sub = IntentDelivering::Sub::Moving;
  Intent intent = d;

  Step s = ExecuteIntent(intent, st, bot, w);
  EXPECT_EQ(s, Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
  EXPECT_EQ(bot.calls[0], "xfer r1 a50");
}

TEST(IntentMachine, MoveRejectionMarksWallAndTerminates) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15});
  MockBot bot;
  bot.move_response = "{\"err\":\"kInvalidMoveBotPathBlocked\"}";
  BotState st;
  st.position = {5, 5};
  st.energy = 1000;

  // Scouting that must move toward a far center.
  IntentScouting sc;
  sc.center = {25, 25};
  sc.sub = IntentScouting::Sub::Moving;
  sc.route.segments = {{8, 8}}; // one segment NE of the bot
  Intent intent = sc;

  Step s = ExecuteIntent(intent, st, bot, w);
  EXPECT_EQ(s, Step::Done);
  // The wall is the first Bresenham step from (5,5) toward (8,8) → (6,6).
  EXPECT_TRUE(w.IsBlocked({6, 6}));
}

// ----------------------------------------------- dig-through (granite) -----

namespace {
// Enclose a needed resource at `c` with a ring of granite (resource id 0).
std::vector<json::LandUpdate> Enclosure(P c) {
  std::vector<json::LandUpdate> v;
  v.push_back(Land(c.x, c.y, false, {{.id = 1, .amount = 50}})); // needed, walled in
  for (int dx = -1; dx <= 1; ++dx)
    for (int dy = -1; dy <= 1; ++dy)
      if (dx || dy)
        v.push_back(Land(c.x + dx, c.y + dy, false, {{.id = 0, .amount = 100}}));
  return v;
}
} // namespace

TEST(World, BlockersTrackNonTraversableResources) {
  auto cfg = MakeConfig(10, 10, {{.id = 1, .amount = 100}});
  World w(cfg);
  json::Update u;
  u.player_id = 1;
  u.land_updates = {Land(5, 5, false, {{.id = 0, .amount = 120}})};
  w.Ingest(u);
  EXPECT_TRUE(w.IsBlocked({5, 5}));
  EXPECT_TRUE(w.IsDiggable({5, 5}));
  EXPECT_EQ(w.MineableAmount({5, 5}, 0), 120);

  // Mined empty → traversable, no longer a blocker.
  json::Update u2;
  u2.player_id = 1;
  u2.land_updates = {Land(5, 5, true, {})};
  w.Ingest(u2);
  EXPECT_FALSE(w.IsDiggable({5, 5}));
  EXPECT_FALSE(w.IsBlocked({5, 5}));
}

TEST(CommanderLogic, HarvestScoutsInsteadOfStallingWhenOreUnreachable) {
  // Late game (Harvest), quota unmet, no reachable/known ore, but the map is
  // mostly unexplored. The bot must SCOUT (to reveal enclosed ore and bumped
  // walls), never Idle — otherwise it stalls in front of enclosures forever.
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 400}});
  Commander c(cfg);
  World w = MakeWorldPartial(cfg, {15, 15}, 2); // small revealed patch, no ore
  Nav fn = Bfs(w.factory_pos, w);

  BotState st;
  st.position = {15, 15};
  st.variant = json::Variant::kMiningBot;
  st.energy = 1000;

  Intent i = CommanderPeer::PickMinerGoal(c, 2, st, w, Commander::Mode::Harvest, fn);
  EXPECT_TRUE(std::holds_alternative<IntentScouting>(i))
      << "Harvest bot with unexplored map must scout, not stall";
}

TEST(CommanderLogic, TryDigTargetsEnclosingWall) {
  auto cfg = MakeConfig(7, 7, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {0, 0}, Enclosure({3, 3}));

  // The needed resource is unreachable normally but reachable by digging.
  Nav normal = Bfs({0, 0}, w);
  EXPECT_FALSE(normal.reached({3, 3}));

  BotState st;
  st.position = {0, 0};
  st.energy = 1000;
  st.variant = json::Variant::kMiningBot;
  Intent i = CommanderPeer::TryDig(c, 2, st, w, normal);

  // It should commit to mining/approaching a granite wall tile, not idle.
  ASSERT_FALSE(std::holds_alternative<IntentIdle>(i));
  std::optional<P> tile;
  if (auto *m = std::get_if<IntentMovingToMine>(&i))
    tile = m->tile;
  else if (auto *m = std::get_if<IntentMining>(&i))
    tile = m->tile;
  ASSERT_TRUE(tile.has_value());
  EXPECT_EQ(w.blockers.count(*tile), 1u);
  EXPECT_EQ(w.blockers[*tile].id, 0); // mining granite to open the enclosure
}

TEST(CommanderLogic, TryMineCommitsRegardlessOfEnergy) {
  // Commit-and-wait: a low-energy bot must still COMMIT to an expensive target
  // (not skip it — skipping permanently starved Adamantite). The recharge wait
  // is the executor's job (see MiningWaitsForEnergyThenMines).
  auto cfg = MakeConfig(30, 30, {{.id = 2, .amount = 100}});
  cfg.resource_configs[2].mine_energy_per_interval = 400;
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 13, false, {{.id = 2, .amount = 80}})});
  Nav nav = Bfs({15, 15}, w);

  BotState st;
  st.position = {15, 15};
  st.variant = json::Variant::kMiningBot;
  st.energy = 240; // far below one Adamantite interval (400)
  EXPECT_FALSE(std::holds_alternative<IntentIdle>(
      CommanderPeer::TryMine(c, 2, st, w, nav)));
}

TEST(CommanderLogic, TryMineDeliversWhenCargoAlreadyFinishesQuota) {
  // Factory holds 395/400 Vibranium; the bot carries the last 5. Mining more is
  // futile — TryMine must NOT commit to it (else the bot hoards the winning
  // cargo and nobody wins). It returns Idle so the ladder falls through to
  // deliver.
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 400}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 13, false, {{.id = 1, .amount = 100}})});
  w.factory_cargo = {{.id = 1, .amount = 395}}; // Remaining(1) = 5
  Nav nav = Bfs({15, 15}, w);

  BotState st;
  st.position = {15, 15};
  st.variant = json::Variant::kMiningBot;
  st.energy = 1000;
  st.cargo = {{.id = 1, .amount = 5}}; // already carrying the finishing 5

  EXPECT_TRUE(std::holds_alternative<IntentIdle>(
      CommanderPeer::TryMine(c, 2, st, w, nav)));
}

TEST(IntentMachine, MiningWaitsForEnergyThenMines) {
  // The bot stays committed to an expensive resource and recharges in place,
  // then mines once it can pay an interval — never abandons it.
  auto cfg = MakeConfig(30, 30, {{.id = 2, .amount = 100}});
  cfg.resource_configs[2].mine_energy_per_interval = 400;
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 16, false, {{.id = 2, .amount = 80}})});
  MockBot bot;
  BotState st;
  st.position = {15, 17}; // adjacent to the resource at (15,16)
  IntentMining m;
  m.tile = {15, 16};
  m.resource_id = 2;
  Intent intent = m;

  st.energy = 200; // < 400 → recharge, stay committed
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Waiting);
  EXPECT_TRUE(bot.calls.empty());

  st.energy = 600; // ≥ 400 → mines now
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
}

TEST(IntentMachine, MiningClearsBlockerTile) {
  // A bot adjacent to a granite blocker mines it (blocker isn't in
  // resource_tiles, only in blockers — MineableAmount must still find it).
  auto cfg = MakeConfig(10, 10, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {0, 0}, {Land(5, 5, false, {{.id = 0, .amount = 80}})});
  MockBot bot;
  BotState st;
  st.position = {5, 6}; // orthogonally adjacent to the granite
  st.energy = 1000;

  IntentMining m;
  m.tile = {5, 5};
  m.resource_id = 0;
  m.dig = true; // digging a blocker — no quota cap, full energy → 80
  Intent intent = m;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
  EXPECT_EQ(bot.calls[0], "mine 5,5 r0 a80");
}

// Unit tests for the commander's decision logic and the intent Step machine
// (Run 2 supply-chain strategy). Network-free: ExecuteIntent is templated on the
// actor, so we drive it with a header-only MockBot, and a friend CommanderPeer
// reaches the commander's private decision methods. Decision methods read the
// per-tick production plan, so tests call CommanderPeer::SetPlan first.

#include "commander.h"
#include "production.h"

#include <gtest/gtest.h>

using namespace miningbots;
using miningbots::client::Bfs;
using miningbots::client::BuildProductionPlan;
using miningbots::client::BuildTargets;
using miningbots::client::Commander;
using miningbots::client::ExecuteIntent;
using miningbots::client::Intent;
using miningbots::client::IntentBuildingBot;
using miningbots::client::IntentCrafting;
using miningbots::client::IntentDelivering;
using miningbots::client::IntentIdle;
using miningbots::client::IntentMining;
using miningbots::client::IntentMovingToMine;
using miningbots::client::IntentScouting;
using miningbots::client::Nav;
using miningbots::client::ProductionPlan;
using miningbots::client::Step;
using miningbots::client::World;
using BotState = miningbots::client::BotState;
using Phase = Commander::Phase;
using V = miningbots::json::Variant;
using P = miningbots::json::Position;

// ----------------------------------------------------------- test doubles --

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
  std::string BuildBot(V v = V::kMiningBot) {
    calls.push_back("build " + miningbots::json::VariantName(v));
    return "{\"job_id\":7}";
  }
  std::string Craft(int recipe_id) {
    calls.push_back("craft " + std::to_string(recipe_id));
    return "{\"job_id\":7}";
  }
};

// Friend peer exposing the commander's private decision methods.
namespace miningbots::client {
struct CommanderPeer {
  static void SetPlan(Commander &c, const World &w) {
    c.plan_ = BuildProductionPlan(w, c.targets_);
  }
  static const ProductionPlan &Plan(Commander &c) { return c.plan_; }
  static Phase DerivePhase(Commander &c, const World &w, const Nav &nav) {
    return c.DerivePhase(w, nav);
  }
  static std::optional<ResourceId> PriorityResource(Commander &c, const World &w,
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
  static std::optional<V> WantBuild(Commander &c, const World &w, Phase p) {
    return c.WantBuild(w, p);
  }
  static std::optional<int> PickCraftRecipe(Commander &c, const World &w) {
    return c.PickCraftRecipe(w);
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
                              World &w, Phase p, const Nav &fnav) {
    return c.PickMinerGoal(id, st, w, p, fnav);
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

// A Run-1 style config: raws as the win condition, no recipes (IsRun2 == false).
json::MapConfig MakeConfig(int w, int h,
                           std::vector<json::ResourceChunk> quota) {
  json::MapConfig c;
  c.max_x = (Kilometer)w;
  c.max_y = (Kilometer)h;
  c.terrain_configs = {{"grass", 200000, 40}, {"mtn", 200000, 120}};
  c.resource_configs = {{"granite", 400000, 200, 20, 0.7f, 1},
                        {"vib", 400000, 200, 20, 0.2f, 1},
                        {"unob", 400000, 200, 20, 0.1f, 1}};
  c.action_scan_radius = 2;
  c.action_scan_max_distance = 10;
  c.win_condition = std::move(quota);
  c.action_buildbot_resource_cost = {
      {json::Variant::kMiningBot, {{.id = 1, .amount = 50}}}};
  return c;
}

// A Run-2 config: 6 raws (Silicon id5 is tier-2), 4 intermediates, Rocket Part,
// the five recipes, per-variant build costs and stats. (IsRun2 == true.)
json::MapConfig MakeRun2Config(int w, int h, int rocket_quota) {
  json::MapConfig c;
  c.max_x = (Kilometer)w;
  c.max_y = (Kilometer)h;
  c.terrain_configs = {{"grass", 200000, 40}};
  c.action_scan_radius = 2;
  c.action_scan_max_distance = 10;
  c.resource_configs = {
      {"Granite", 400000, 200, 20, 0.7f, 1},  {"Vibranium", 400000, 200, 20, 0.2f, 1},
      {"Adamantite", 800000, 400, 20, 0.2f, 1}, {"Unobtanium", 400000, 200, 20, 0.1f, 1},
      {"Copper", 400000, 200, 20, 0.3f, 1},   {"Silicon", 800000, 400, 20, 0.3f, 2},
      {"Steel", 0, 0, 0, 0.0f, 1},            {"Circuit", 0, 0, 0, 0.0f, 1},
      {"Composite", 0, 0, 0, 0.0f, 1},        {"ReactorCore", 0, 0, 0, 0.0f, 1},
      {"RocketPart", 0, 0, 0, 0.0f, 1}};
  c.win_condition = {{.id = 10, .amount = (Kilogram)rocket_quota}};
  c.craft_recipes = {
      {"Steel", 6, 1, {{0, 3}, {2, 1}, {4, 1}}, 200, 200000},
      {"Circuit", 7, 1, {{1, 2}, {0, 1}, {5, 1}}, 200, 400000},
      {"Composite", 8, 1, {{6, 2}, {1, 1}}, 300, 200000},
      {"ReactorCore", 9, 1, {{2, 1}, {3, 1}, {5, 1}}, 500, 1200000},
      {"RocketPart", 10, 1, {{6, 2}, {8, 1}, {7, 1}, {9, 1}}, 800, 2000000}};
  c.action_buildbot_resource_cost = {
      {json::Variant::kFactoryBot, {{.id = 1, .amount = 400}, {.id = 2, .amount = 50}}},
      {json::Variant::kMiningBot, {{.id = 1, .amount = 50}}},
      {json::Variant::kAdvancedMinerBot, {{.id = 6, .amount = 10}, {.id = 8, .amount = 10}}},
      {json::Variant::kHaulerBot, {{.id = 6, .amount = 10}, {.id = 7, .amount = 5}}},
      {json::Variant::kScoutBot, {{.id = 6, .amount = 4}}}};
  json::VariantConfig miner{V::kMiningBot, 100, 1.0f, true, false, 2, 7, 0, 1.0f, 0, 0, 0, 0};
  json::VariantConfig adv{V::kAdvancedMinerBot, 100, 1.0f, true, true, 2, 7, 0, 1.0f, 0, 0, 0, 0};
  json::VariantConfig haul{V::kHaulerBot, 2000, 1.0f, false, false, 0, 0, 0, 1.0f, 0, 0, 0, 0};
  json::VariantConfig scout{V::kScoutBot, 0, 2.0f, false, false, 4, 15, 2, 2.0f, 0, 0, 0, 0};
  c.variant_configs = {miner, adv, haul, scout};
  return c;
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

World MakeWorldPartial(const json::MapConfig &cfg, P fpos, int patch,
                       const std::vector<json::LandUpdate> &extra = {}) {
  World w(cfg);
  json::Update u;
  u.player_id = 1;
  for (int x = fpos.x - patch; x <= fpos.x + patch; ++x)
    for (int y = fpos.y - patch; y <= fpos.y + patch; ++y)
      if (x >= 0 && x < cfg.max_x && y >= 0 && y < cfg.max_y)
        u.land_updates.push_back(Land(x, y, true));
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

// ============================ production planner ============================

TEST(Production, ExpandsRocketPartSupplyChain) {
  auto cfg = MakeRun2Config(20, 20, 2); // quota = 2 Rocket Parts
  World w(cfg);
  ProductionPlan plan = BuildProductionPlan(w, BuildTargets{});
  // Recipe-derived raw demand for 2 rocket parts (see DESIGN math, ×10 = quota 20).
  EXPECT_EQ(plan.GrossDemand(0), 26); // Granite
  EXPECT_EQ(plan.GrossDemand(2), 10); // Adamantite
  EXPECT_EQ(plan.GrossDemand(4), 8);  // Copper
  EXPECT_EQ(plan.GrossDemand(5), 4);  // Silicon
  // Intermediate craft batches.
  EXPECT_EQ(plan.CraftTarget(6), 8);  // Steel (4 for rockets + 4 for composites)
  EXPECT_EQ(plan.CraftTarget(10), 2); // Rocket Part
}

TEST(Production, NetDemandSubtractsFactoryStockAndInflight) {
  auto cfg = MakeRun2Config(20, 20, 2);
  World w(cfg);
  json::Update u;
  u.player_id = 1;
  json::BotUpdate f; // factory already holds some Granite + a finished Steel
  f.id = 1;
  f.player_id = 1;
  f.position = {10, 10};
  f.variant = json::Variant::kFactoryBot;
  f.current_energy = 1000;
  f.cargo = {{.id = 0, .amount = 6}, {.id = 6, .amount = 8}};
  json::BotUpdate m; // a miner carrying Granite in flight
  m.id = 2;
  m.player_id = 1;
  m.position = {10, 11};
  m.variant = json::Variant::kMiningBot;
  m.current_energy = 1000;
  m.cargo = {{.id = 0, .amount = 4}};
  u.bot_updates = {f, m};
  w.Ingest(u);

  ProductionPlan plan = BuildProductionPlan(w, BuildTargets{});
  // Holding 8 Steel covers all Steel demand → no Steel-derived Granite needed.
  // Granite still needed only via Circuit (2). Net = 2 - 6 onhand - 4 inflight → 0.
  EXPECT_EQ(plan.NetDemand(6), 0); // Steel fully stocked
  EXPECT_EQ(plan.NetDemand(0), 0); // Granite covered by stock + inflight
}

TEST(Production, BuildTargetsAddIntermediateDemand) {
  auto cfg = MakeRun2Config(20, 20, 1);
  World w(cfg);
  ProductionPlan base = BuildProductionPlan(w, BuildTargets{});
  ProductionPlan withbots = BuildProductionPlan(w, BuildTargets{/*adv=*/1, 0, 0});
  // An Advanced Miner costs 10 Steel + 10 Composite → more Steel to craft.
  EXPECT_GT(withbots.GrossDemand(6), base.GrossDemand(6));
}

// ============================ crafting scheduler ============================

TEST(CommanderLogic, PickCraftRecipeFollowsDependencyOrder) {
  auto cfg = MakeRun2Config(20, 20, 4);
  Commander c(cfg);
  World w = MakeWorld(cfg, {10, 10});
  // Factory holds raws enough for a Steel craft (3 Granite + 1 Adam + 1 Copper).
  w.factory_cargo = {{.id = 0, .amount = 9}, {.id = 2, .amount = 3}, {.id = 4, .amount = 3}};
  // Sync the factory bot's energy/cargo so PickCraftRecipe reads it.
  w.our_bots[1].cargo = w.factory_cargo;
  w.our_bots[1].energy = 1000;
  CommanderPeer::SetPlan(c, w);
  auto recipe = CommanderPeer::PickCraftRecipe(c, w);
  ASSERT_TRUE(recipe.has_value());
  EXPECT_EQ(cfg.craft_recipes[*recipe].output_id, 6); // Steel — the only craftable
}

// ============================== build trigger ===============================

TEST(CommanderLogic, WantBuildPicksAdvancedMinerWhenIntermediatesOnHand) {
  auto cfg = MakeRun2Config(20, 20, 4);
  Commander c(cfg);
  World w = MakeWorld(cfg, {10, 10});
  // Advanced miners are built only AFTER the factories (assembler + 2 extras)
  // and the basic miners are up. Satisfy those, then with Steel + Composite on
  // hand the next build is the advanced miner.
  w.our_bots[201].variant = V::kFactoryBot; // extra factory 1
  w.our_bots[202].variant = V::kFactoryBot; // extra factory 2
  w.our_bots[102].variant = V::kMiningBot;
  w.our_bots[103].variant = V::kMiningBot;
  w.factory_cargo = {{.id = 6, .amount = 10}, {.id = 8, .amount = 10}};
  CommanderPeer::SetPlan(c, w);
  auto v = CommanderPeer::WantBuild(c, w, Phase::Bootstrap);
  ASSERT_TRUE(v.has_value());
  EXPECT_EQ(*v, V::kAdvancedMinerBot);
}

TEST(CommanderLogic, WantBuildNeverPicksExtraFactory) {
  // Single-assembler plan (target_extra_factories = 0): even with the full
  // 400-Vibranium + 50-Adamantite factory price on hand, WantBuild never builds
  // a 2nd factory — batch data showed it collapsed the run (14-18 Rockets → ~2).
  auto cfg = MakeRun2Config(20, 20, 4); // 20x20 → target_basic_miners = 2
  Commander c(cfg);
  World w = MakeWorld(cfg, {10, 10});
  auto add = [&](BotId id, V v) {
    BotState s;
    s.variant = v;
    s.position = {10, 10};
    s.energy = 1000;
    w.our_bots[id] = s;
  };
  add(2, V::kAdvancedMinerBot);        // step 1 (first advanced miner) satisfied
  add(3, V::kMiningBot);               // step 2 (basic fleet) satisfied
  add(4, V::kMiningBot);
  w.factory_cargo = {{.id = 1, .amount = 400}, {.id = 2, .amount = 50}};
  w.our_bots[1].cargo = w.factory_cargo;
  CommanderPeer::SetPlan(c, w);
  auto v = CommanderPeer::WantBuild(c, w, Phase::Bootstrap);
  if (v.has_value())
    EXPECT_NE(*v, V::kFactoryBot); // must never be a factory
}

TEST(CommanderLogic, WantBuildNoneInConverge) {
  auto cfg = MakeRun2Config(20, 20, 4);
  Commander c(cfg);
  World w = MakeWorld(cfg, {10, 10});
  w.factory_cargo = {{.id = 6, .amount = 10}, {.id = 8, .amount = 10}};
  CommanderPeer::SetPlan(c, w);
  EXPECT_FALSE(CommanderPeer::WantBuild(c, w, Phase::Converge).has_value());
}

TEST(CommanderLogic, Run1WantBuildSuppressedWhenQuotaNearlyMet) {
  // Run-1 fallback: holds the 50 cost but Remaining (20) ≤ cost(50)+margin(50).
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 80}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15});
  w.factory_cargo = {{.id = 1, .amount = 60}}; // Remaining(1) = 20
  CommanderPeer::SetPlan(c, w);
  EXPECT_FALSE(CommanderPeer::WantBuild(c, w, Phase::Expand).has_value());
}

// ============================== tier-2 gating ===============================

TEST(CommanderLogic, OnlyAdvancedMinerTargetsSilicon) {
  auto cfg = MakeRun2Config(20, 20, 4);
  Commander c(cfg);
  // The only reachable resource is Silicon (tier-2) next to the factory.
  World w = MakeWorld(cfg, {10, 10}, {Land(10, 8, false, {{.id = 5, .amount = 60}})});
  CommanderPeer::SetPlan(c, w);
  Nav fn = Bfs(w.factory_pos, w);

  BotState basic;
  basic.position = {10, 10};
  basic.variant = V::kMiningBot;
  basic.energy = 1000;
  Intent i_basic = CommanderPeer::PickMinerGoal(c, 2, basic, w, Phase::Expand, fn);
  // A standard miner cannot take Silicon → it must not commit to mining it.
  EXPECT_FALSE(std::holds_alternative<IntentMining>(i_basic));
  EXPECT_FALSE(std::holds_alternative<IntentMovingToMine>(i_basic));

  BotState adv;
  adv.position = {10, 10};
  adv.variant = V::kAdvancedMinerBot;
  adv.energy = 1000;
  Intent i_adv = CommanderPeer::PickMinerGoal(c, 3, adv, w, Phase::Expand, fn);
  bool mines = std::holds_alternative<IntentMining>(i_adv) ||
               std::holds_alternative<IntentMovingToMine>(i_adv);
  EXPECT_TRUE(mines) << "advanced miner should mine tier-2 Silicon";
}

// ============================== AxisCenters =================================

TEST(CommanderLogic, AxisCentersTileAndSnap) {
  Commander c(MakeConfig(30, 30, {{.id = 1, .amount = 100}}));
  auto xs = CommanderPeer::AxisCenters(c, 30, 2);
  EXPECT_EQ(xs, (std::vector<int>{2, 7, 12, 17, 22, 27}));
  auto small = CommanderPeer::AxisCenters(c, 10, 2);
  EXPECT_EQ(small, (std::vector<int>{2, 7}));
}

// =============================== phases =====================================

TEST(CommanderLogic, PhaseConvergeWhenNothingLeftToMine) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15});
  w.factory_cargo = {{.id = 1, .amount = 100}}; // quota met → net demand 0
  CommanderPeer::SetPlan(c, w);
  Nav fn = Bfs(w.factory_pos, w);
  EXPECT_EQ(CommanderPeer::DerivePhase(c, w, fn), Phase::Converge);
}

TEST(CommanderLogic, KnownReachableMassIgnoresWalledOffResource) {
  auto cfg = MakeConfig(8, 8, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w(cfg);
  RevealAll(w, 8, 8);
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
  u.bot_updates = {f};
  w.Ingest(u);

  Nav fn = Bfs(w.factory_pos, w);
  EXPECT_EQ(w.KnownMass(1), 80);
  EXPECT_EQ(CommanderPeer::KnownReachableMass(c, 1, w, fn), 0);
}

// =========================== PriorityResource ===============================

TEST(CommanderLogic, PriorityPicksHigherCompletionRisk) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}, {.id = 2, .amount = 40}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 13, false, {{.id = 1, .amount = 100}}),
                       Land(17, 15, false, {{.id = 2, .amount = 10}})});
  CommanderPeer::SetPlan(c, w);
  Nav fn = Bfs(w.factory_pos, w);
  auto pri = CommanderPeer::PriorityResource(c, w, fn);
  ASSERT_TRUE(pri.has_value());
  EXPECT_EQ(*pri, 2);
}

// ================================ MineWant ==================================

TEST(MineWant, ReservesReturnTripByDistance) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 1000}});
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 14, false, {{.id = 1, .amount = 1000}}),
                       Land(2, 2, false, {{.id = 1, .amount = 1000}})});
  BotState st;
  st.energy = 1000;
  int near = miningbots::client::detail::MineWant(st, w, {15, 14}, 1, false, 1000);
  int far = miningbots::client::detail::MineWant(st, w, {2, 2}, 1, false, 1000);
  EXPECT_GT(near, far);
  EXPECT_GT(near, 0);
}

TEST(MineWant, CapsAtNeed) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 1000}});
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 14, false, {{.id = 1, .amount = 1000}})});
  BotState st;
  st.energy = 1000;
  EXPECT_EQ(miningbots::client::detail::MineWant(st, w, {15, 14}, 1, false, 30), 30);
}

TEST(MineWant, CapsAtCargoSpace) {
  // A Run-2 mining bot caps out at its 100 kg cargo capacity.
  auto cfg = MakeRun2Config(30, 30, 4);
  World w = MakeWorld(cfg, {15, 15},
                      {Land(15, 14, false, {{.id = 0, .amount = 1000}})});
  BotState st;
  st.variant = V::kMiningBot;
  st.energy = 1000; // enough to mine well beyond the 30 kg of free cargo
  st.cargo = {{.id = 0, .amount = 70}}; // already carrying 70 → only 30 free
  EXPECT_EQ(miningbots::client::detail::MineWant(st, w, {15, 14}, 0, false, 1000), 30);
}

TEST(MineWant, MakesProgressWhenLowEnergy) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 1000}});
  World w = MakeWorld(cfg, {15, 15}, {Land(2, 2, false, {{.id = 1, .amount = 1000}})});
  BotState st;
  st.energy = 250;
  EXPECT_EQ(miningbots::client::detail::MineWant(st, w, {2, 2}, 1, false, 1000), 20);
}

// ============================= BestScanCenter ===============================

TEST(CommanderLogic, BestScanCenterNoneWhenFullyKnown) {
  auto cfg = MakeConfig(10, 10, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {5, 5});
  CommanderPeer::SetPlan(c, w);
  BotState st;
  st.position = {0, 0};
  EXPECT_FALSE(CommanderPeer::BestScanCenter(c, 2, st, w).has_value());
}

TEST(CommanderLogic, BestScanCenterPrefersNearerUnknown) {
  auto cfg = MakeConfig(10, 10, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w(cfg);
  CommanderPeer::SetPlan(c, w);
  BotState st;
  st.position = {0, 0};
  auto center = CommanderPeer::BestScanCenter(c, 2, st, w);
  ASSERT_TRUE(center.has_value());
  EXPECT_TRUE((*center == P{2, 2}));
}

// =========================== reservation prune ==============================

TEST(CommanderLogic, PruneReleasesReservationWhenOwnerNotMining) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15}, {Land(10, 10, false, {{.id = 1, .amount = 50}})});

  CommanderPeer::Reserve(c, {10, 10}, 2);
  IntentMining m;
  m.tile = {10, 10};
  m.resource_id = 1;
  CommanderPeer::SetIntent(c, 2, m);
  CommanderPeer::Prune(c, w);
  EXPECT_EQ(CommanderPeer::MineReservationCount(c), 1u);

  CommanderPeer::SetIntent(c, 2, IntentIdle{});
  CommanderPeer::Prune(c, w);
  EXPECT_EQ(CommanderPeer::MineReservationCount(c), 0u);
}

// =========================== intent Step machine ============================

TEST(IntentMachine, ScoutingScansInRangeThenDone) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15});
  MockBot bot;
  BotState st;
  st.position = {15, 15};
  st.energy = 1000;
  IntentScouting sc;
  sc.center = {15, 15};
  Intent intent = sc;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
  EXPECT_EQ(bot.calls[0], "scan 15,15");
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Done);
}

TEST(IntentMachine, MiningEmptyTileTerminatesWithoutAction) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15});
  MockBot bot;
  BotState st;
  st.position = {15, 15};
  st.energy = 1000;
  IntentMining m;
  m.tile = {10, 10};
  m.resource_id = 1;
  Intent intent = m;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Done);
  EXPECT_TRUE(bot.calls.empty());
}

TEST(IntentMachine, MiningIssuesThenDone) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15}, {Land(10, 10, false, {{.id = 1, .amount = 50}})});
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
  EXPECT_TRUE(bot.calls[0].starts_with("mine 10,10 r1 a"));
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Done);
}

TEST(IntentMachine, MiningWaitsWhenLowEnergy) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15}, {Land(10, 10, false, {{.id = 1, .amount = 50}})});
  MockBot bot;
  BotState st;
  st.position = {10, 11};
  st.energy = 100;
  IntentMining m;
  m.tile = {10, 10};
  m.resource_id = 1;
  Intent intent = m;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Waiting);
  EXPECT_TRUE(bot.calls.empty());
}

TEST(IntentMachine, DeliveringAdjacentTransfersCargo) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15});
  MockBot bot;
  BotState st;
  st.position = {15, 16};
  st.energy = 1000;
  st.cargo = {{.id = 1, .amount = 50}};
  IntentDelivering d;
  d.factory_id = 1;
  d.factory_pos = {15, 15};
  d.sub = IntentDelivering::Sub::Moving;
  Intent intent = d;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
  EXPECT_EQ(bot.calls[0], "xfer r1 a50");
}

TEST(IntentMachine, CraftingIssuesThenDone) {
  auto cfg = MakeRun2Config(20, 20, 4);
  World w = MakeWorld(cfg, {10, 10});
  MockBot bot;
  BotState st; // a factory with Steel inputs on hand
  st.position = {10, 10};
  st.variant = V::kFactoryBot;
  st.energy = 1000;
  st.cargo = {{.id = 0, .amount = 3}, {.id = 2, .amount = 1}, {.id = 4, .amount = 1}};
  IntentCrafting cr;
  cr.recipe_id = 0; // Steel
  Intent intent = cr;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
  EXPECT_EQ(bot.calls[0], "craft 0");
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Done);
}

TEST(IntentMachine, BuildingAdvancedMinerSendsVariant) {
  auto cfg = MakeRun2Config(20, 20, 4);
  World w = MakeWorld(cfg, {10, 10});
  MockBot bot;
  BotState st;
  st.position = {10, 10};
  st.variant = V::kFactoryBot;
  st.energy = 2000;
  st.cargo = {{.id = 6, .amount = 10}, {.id = 8, .amount = 10}};
  IntentBuildingBot b;
  b.variant = V::kAdvancedMinerBot;
  Intent intent = b;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
  EXPECT_EQ(bot.calls[0], "build kAdvancedMinerBot");
}

TEST(IntentMachine, MoveRejectionMarksWallAndTerminates) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {15, 15});
  MockBot bot;
  bot.move_response = "{\"err\":\"kInvalidMoveBotPathBlocked\"}";
  BotState st;
  st.position = {5, 5};
  st.energy = 1000;
  IntentScouting sc;
  sc.center = {25, 25};
  sc.sub = IntentScouting::Sub::Moving;
  sc.route.segments = {{8, 8}};
  Intent intent = sc;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Done);
  EXPECT_TRUE(w.IsBlocked({6, 6}));
}

// ============================= dig-through ==================================

namespace {
std::vector<json::LandUpdate> Enclosure(P c) {
  std::vector<json::LandUpdate> v;
  v.push_back(Land(c.x, c.y, false, {{.id = 1, .amount = 50}}));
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

  json::Update u2;
  u2.player_id = 1;
  u2.land_updates = {Land(5, 5, true, {})};
  w.Ingest(u2);
  EXPECT_FALSE(w.IsDiggable({5, 5}));
  EXPECT_FALSE(w.IsBlocked({5, 5}));
}

TEST(CommanderLogic, ConvergeScoutsInsteadOfStallingWhenOreUnreachable) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 400}});
  Commander c(cfg);
  World w = MakeWorldPartial(cfg, {15, 15}, 2); // small revealed patch, no ore
  CommanderPeer::SetPlan(c, w);
  Nav fn = Bfs(w.factory_pos, w);
  BotState st;
  st.position = {15, 15};
  st.variant = json::Variant::kMiningBot;
  st.energy = 1000;
  Intent i = CommanderPeer::PickMinerGoal(c, 2, st, w, Phase::Converge, fn);
  EXPECT_TRUE(std::holds_alternative<IntentScouting>(i))
      << "bot with unexplored map and unmet demand must scout, not stall";
}

TEST(CommanderLogic, TryDigTargetsEnclosingWall) {
  auto cfg = MakeConfig(7, 7, {{.id = 1, .amount = 100}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {0, 0}, Enclosure({3, 3}));
  CommanderPeer::SetPlan(c, w);
  Nav normal = Bfs({0, 0}, w);
  EXPECT_FALSE(normal.reached({3, 3}));

  BotState st;
  st.position = {0, 0};
  st.energy = 1000;
  st.variant = json::Variant::kMiningBot;
  Intent i = CommanderPeer::TryDig(c, 2, st, w, normal);

  ASSERT_FALSE(std::holds_alternative<IntentIdle>(i));
  std::optional<P> tile;
  if (auto *m = std::get_if<IntentMovingToMine>(&i))
    tile = m->tile;
  else if (auto *m = std::get_if<IntentMining>(&i))
    tile = m->tile;
  ASSERT_TRUE(tile.has_value());
  EXPECT_EQ(w.blockers.count(*tile), 1u);
  EXPECT_EQ(w.blockers[*tile].id, 0);
}

TEST(CommanderLogic, TryMineCommitsRegardlessOfEnergy) {
  auto cfg = MakeConfig(30, 30, {{.id = 2, .amount = 100}});
  cfg.resource_configs[2].mine_energy_per_interval = 400;
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15}, {Land(15, 13, false, {{.id = 2, .amount = 80}})});
  CommanderPeer::SetPlan(c, w);
  Nav nav = Bfs({15, 15}, w);
  BotState st;
  st.position = {15, 15};
  st.variant = json::Variant::kMiningBot;
  st.energy = 240;
  EXPECT_FALSE(std::holds_alternative<IntentIdle>(
      CommanderPeer::TryMine(c, 2, st, w, nav)));
}

TEST(CommanderLogic, TryMineDeliversWhenCargoAlreadyCoversNeed) {
  auto cfg = MakeConfig(30, 30, {{.id = 1, .amount = 400}});
  Commander c(cfg);
  World w = MakeWorld(cfg, {15, 15}, {Land(15, 13, false, {{.id = 1, .amount = 100}})});
  w.factory_cargo = {{.id = 1, .amount = 395}}; // Remaining(1) = 5
  BotState st;
  st.position = {15, 15};
  st.variant = json::Variant::kMiningBot;
  st.energy = 1000;
  st.cargo = {{.id = 1, .amount = 5}}; // carrying the finishing 5 (in flight)
  // Register the miner so its cargo counts as in-flight in the plan.
  w.our_bots[2] = st;
  CommanderPeer::SetPlan(c, w);
  Nav nav = Bfs({15, 15}, w);
  EXPECT_TRUE(std::holds_alternative<IntentIdle>(
      CommanderPeer::TryMine(c, 2, st, w, nav)));
}

TEST(IntentMachine, MiningWaitsForEnergyThenMines) {
  auto cfg = MakeConfig(30, 30, {{.id = 2, .amount = 100}});
  cfg.resource_configs[2].mine_energy_per_interval = 400;
  World w = MakeWorld(cfg, {15, 15}, {Land(15, 16, false, {{.id = 2, .amount = 80}})});
  MockBot bot;
  BotState st;
  st.position = {15, 17};
  IntentMining m;
  m.tile = {15, 16};
  m.resource_id = 2;
  Intent intent = m;
  st.energy = 200;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Waiting);
  EXPECT_TRUE(bot.calls.empty());
  st.energy = 600;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
}

TEST(IntentMachine, MiningClearsBlockerTile) {
  auto cfg = MakeConfig(10, 10, {{.id = 1, .amount = 100}});
  World w = MakeWorld(cfg, {0, 0}, {Land(5, 5, false, {{.id = 0, .amount = 80}})});
  MockBot bot;
  BotState st;
  st.position = {5, 6};
  st.energy = 1000;
  IntentMining m;
  m.tile = {5, 5};
  m.resource_id = 0;
  m.dig = true;
  Intent intent = m;
  EXPECT_EQ(ExecuteIntent(intent, st, bot, w), Step::Issued);
  ASSERT_EQ(bot.calls.size(), 1u);
  EXPECT_EQ(bot.calls[0], "mine 5,5 r0 a80");
}

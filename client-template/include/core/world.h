#pragma once

// World: pure data + ingestion (DESIGN v3 §2, §8). Mirrors the slice of server
// state our player can see, plus learned facts (walls discovered via
// kCancelledPathBlocked). No decisions live here — downstream modules
// (commander, intents, pathing) read this as the source of truth.
//
// Grid representation (E2): the dense, BFS-hot per-tile fields
// (known / traversable / blocked / terrain) are FLAT ARRAYS sized
// max_x * max_y for O(1) access and linear scaling to 100x100. The sparse
// needed-resource data lives in `resource_tiles` (a small map) so finders can
// iterate just the resource tiles rather than the whole grid.

#include "base_types.h"
#include "json/bot_update.h"
#include "json/job_status.h"
#include "json/job_update.h"
#include "json/land_update.h"
#include "json/map_config.h"
#include "json/resource_chunk.h"
#include "json/update.h"
#include "json/variant.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace miningbots::client {

// Per-bot server facts. Control state (intent, action-in-flight) lives in the
// commander's fleet record, NOT here — World holds only what the server tells
// us. `job_id` is therefore the raw server value (0 = idle), with no sentinel.
struct BotState {
  json::Position position{0, 0};
  json::Variant variant{json::Variant::kMiningBot};
  Energy_t energy{0};
  JobId job_id{0};
  std::vector<json::ResourceChunk> cargo;
  // Transient (NOT from the server): set by the execute layer when the server
  // rejects an action with kBotAlreadyHasJob — our cached job_id lagged and the
  // bot is actually busy. The commander backs the bot off for a few updates
  // instead of hammering the same command (the move-reissue loop).
  bool server_busy{false};
};

class World {
public:
  explicit World(const json::MapConfig &config) : config_(config) {
    max_x_ = config_.max_x;
    max_y_ = config_.max_y;
    cells_ = (size_t)std::max(0, (int)max_x_) * (size_t)std::max(0, (int)max_y_);
    known_.assign(cells_, 0);
    traversable_.assign(cells_, 0);
    blocked_.assign(cells_, 0);
    terrain_.assign(cells_, 0);
    for (const auto &w : config_.win_condition)
      if (w.amount > 0)
        quota_required[w.id] = w.amount;
    // Tiles worth tracking are those carrying a *mineable* resource (rarity > 0
    // and a positive mine amount). In Run 2 the win condition is a crafted good
    // (Rocket Part), so we can no longer key tracking off quota_required — we'd
    // track nothing. Tracking the mineable raws instead is what feeds the
    // supply-chain demand model.
    for (ResourceId id = 0; id < config_.resource_configs.size(); ++id) {
      const auto &rc = config_.resource_configs[id];
      if (rc.rarity > 0.0f && rc.mine_amount_per_interval > 0)
        tracked_resources.insert(id);
    }
    // Defensive: any win-condition resource that is itself mineable (Run-1
    // servers) must stay tracked so the old behaviour still works.
    for (const auto &[id, req] : quota_required)
      if (id < config_.resource_configs.size() &&
          config_.resource_configs[id].mine_amount_per_interval > 0 &&
          config_.resource_configs[id].rarity > 0.0f)
        tracked_resources.insert(id);
  }

  void Ingest(const json::Update &update) {
    if (our_player_id == 0)
      our_player_id = update.player_id;
    ++update_seq_;
    IngestBots(update.bot_updates);
    IngestLand(update.land_updates);
    IngestJobs(update.job_updates);
  }

  // Monotonic count of server updates ingested — a coarse clock the commander
  // uses to time short per-bot back-offs (no wall clock in the hot path).
  uint64_t update_seq() const { return update_seq_; }

  // -------- grid queries (flat-array backed) ------------------------------

  bool InBounds(int x, int y) const {
    return x >= 0 && x < max_x_ && y >= 0 && y < max_y_;
  }
  size_t Idx(int x, int y) const {
    return (size_t)y * (size_t)max_x_ + (size_t)x;
  }

  bool IsKnown(json::Position p) const {
    if (!InBounds(p.x, p.y))
      return false;
    return known_[Idx(p.x, p.y)] != 0;
  }

  // A wall for pathing: out of bounds, a learned block, or a known
  // non-traversable tile (resource tile not yet mined empty).
  bool IsBlocked(json::Position p) const {
    if (!InBounds(p.x, p.y))
      return true;
    size_t i = Idx(p.x, p.y);
    if (blocked_[i])
      return true;
    return known_[i] != 0 && traversable_[i] == 0;
  }

  void MarkBlocked(json::Position p) {
    if (InBounds(p.x, p.y))
      blocked_[Idx(p.x, p.y)] = 1;
  }

  TerrainId TerrainAt(json::Position p) const {
    if (!InBounds(p.x, p.y))
      return 0;
    return terrain_[Idx(p.x, p.y)];
  }

  // A blocked tile whose contents we know — i.e. one we can mine through.
  bool IsDiggable(json::Position p) const { return blockers.count(p) > 0; }

  // Amount of `id` mineable on a tile, from either the needed-resource view or
  // the blocker view (a tile can appear in both).
  int MineableAmount(json::Position p, ResourceId id) const {
    auto it = resource_tiles.find(p);
    if (it != resource_tiles.end())
      for (const auto &c : it->second)
        if (c.id == id && c.amount > 0)
          return c.amount;
    auto bit = blockers.find(p);
    if (bit != blockers.end() && bit->second.id == id && bit->second.amount > 0)
      return bit->second.amount;
    return 0;
  }

  // -------- resource / quota accounting -----------------------------------

  int FactoryHolding(ResourceId id) const {
    int have = 0;
    for (const auto &c : factory_cargo)
      if (c.id == id)
        have += c.amount;
    return have;
  }

  int Remaining(ResourceId id) const {
    auto req = quota_required.find(id);
    if (req == quota_required.end())
      return 0;
    return std::max(0, req->second - FactoryHolding(id));
  }

  // Total known mass of `id` on the map (ignores reachability — see the
  // commander's KnownReachableMass for the haul-aware version).
  int KnownMass(ResourceId id) const {
    int mass = 0;
    for (const auto &[pos, chunks] : resource_tiles)
      for (const auto &c : chunks)
        if (c.id == id && c.amount > 0)
          mass += c.amount;
    return mass;
  }

  Rarity_t Rarity(ResourceId id) const {
    if (id < config_.resource_configs.size())
      return config_.resource_configs[id].rarity;
    return 1.0f;
  }

  bool TileHasNeededResource(json::Position p) const {
    auto it = resource_tiles.find(p);
    if (it == resource_tiles.end())
      return false;
    for (const auto &c : it->second)
      if (c.amount > 0 && quota_required.count(c.id) && Remaining(c.id) > 0)
        return true;
    return false;
  }

  // -------- energy helpers ------------------------------------------------

  Energy_t MoveEnergyOf(TerrainId t) const {
    if (t < config_.terrain_configs.size())
      return config_.terrain_configs[t].move_energy_per_interval;
    return 40;
  }

  Energy_t MineEnergyOf(ResourceId r) const {
    if (r < config_.resource_configs.size())
      return config_.resource_configs[r].mine_energy_per_interval;
    return 200;
  }

  int MineAmountOf(ResourceId r) const {
    if (r < config_.resource_configs.size())
      return config_.resource_configs[r].mine_amount_per_interval;
    return 20;
  }

  // -------- Run 2: resource tier & per-variant stats ----------------------

  uint8_t ResourceTier(ResourceId r) const {
    if (r < config_.resource_configs.size())
      return config_.resource_configs[r].mine_tier;
    return 1;
  }

  bool CanMine(json::Variant v) const {
    if (const auto *vc = config_.VariantOf(v))
      return vc->can_mine;
    // Run-1 fallback: only mining bots mine.
    return v == json::Variant::kMiningBot;
  }

  bool CanMineTier2(json::Variant v) const {
    if (const auto *vc = config_.VariantOf(v))
      return vc->can_mine_tier2;
    return false;
  }

  // Cargo cap in kg; a large sentinel for "unlimited" (factory, or no config).
  int CargoCapacity(json::Variant v) const {
    if (const auto *vc = config_.VariantOf(v))
      return vc->cargo_capacity < 0 ? kUnlimitedCargo : vc->cargo_capacity;
    return kUnlimitedCargo;
  }

  Kilometer ScanRadiusOf(json::Variant v) const {
    if (const auto *vc = config_.VariantOf(v); vc && vc->scan_radius > 0)
      return vc->scan_radius;
    return config_.action_scan_radius;
  }

  Kilometer ScanMaxDistOf(json::Variant v) const {
    if (const auto *vc = config_.VariantOf(v); vc && vc->scan_max_distance > 0)
      return vc->scan_max_distance;
    return config_.action_scan_max_distance;
  }

  Kilometer BuffRadiusOf(json::Variant v) const {
    if (const auto *vc = config_.VariantOf(v))
      return vc->buff_radius;
    return 0;
  }

  bool IsRun2() const { return !config_.craft_recipes.empty(); }

  int CountVariant(json::Variant v) const {
    int n = 0;
    for (const auto &[id, st] : our_bots)
      if (st.variant == v)
        ++n;
    return n;
  }

  static constexpr int kUnlimitedCargo = 1 << 20;

  Energy_t MaxMoveEnergy() const {
    Energy_t mx = 40;
    for (const auto &t : config_.terrain_configs)
      mx = std::max<Energy_t>(mx, t.move_energy_per_interval);
    return mx;
  }

  // Energy to enter `to`: the actual terrain cost when known, else the
  // conservative map maximum (so we never under-budget into the unknown).
  Energy_t NextStepMoveEnergy(json::Position to) const {
    if (IsKnown(to))
      return MoveEnergyOf(TerrainAt(to));
    return MaxMoveEnergy();
  }

  // Scan reach is PER-VARIANT (a MiningBot reaches 7) and the server measures it
  // as MANHATTAN distance. Empirically, scans at logged Manhattan 6-7 still get
  // rejected while ≤5 always pass — the bot's real (server-side) position lags
  // our last update by a tile or two, so a scan issued at the reported boundary
  // is out of range by the time the server processes it. Hold back a 2-tile
  // SAFETY MARGIN so a scan is only issued when it is in range even after that
  // lag. (Margin chosen from the observed 6/7-reject cutoff.)
  static constexpr int kScanSafetyMargin = 2;
  bool InScanRange(json::Position from, json::Position center,
                   json::Variant v) const {
    int d = std::max(1, (int)ScanMaxDistOf(v) - kScanSafetyMargin);
    int dx = std::abs((int)from.x - (int)center.x);
    int dy = std::abs((int)from.y - (int)center.y);
    return dx + dy <= d;
  }

  // A scan center the server rejected as out-of-range even though our local
  // check passed (the nearest reachable approach is past true range — an
  // edge/walled center). Blacklisted so the scan picker never re-chooses it and
  // loops a miner onto the same doomed scan (one bad center caused 20+ rejects).
  void MarkScanUnreachable(json::Position p) { scan_unreachable_.insert(p); }
  bool ScanUnreachable(json::Position p) const {
    return scan_unreachable_.count(p) > 0;
  }

  // -------- accessors -----------------------------------------------------

  const json::MapConfig &config() const { return config_; }
  Kilometer max_x() const { return max_x_; }
  Kilometer max_y() const { return max_y_; }

  // -------- public data ---------------------------------------------------

  PlayerId our_player_id{0};
  BotId factory_id{0};   // the ASSEMBLER (holds the win); == assembler_id
  json::Position factory_pos{0, 0};
  std::vector<json::ResourceChunk> factory_cargo; // the assembler's cargo
  BotId assembler_id{0};            // stable: first factory ever seen
  std::vector<BotId> factory_ids;   // all our factories (assembler + refineries)

  std::unordered_map<BotId, BotState> our_bots;
  std::unordered_map<BotId, json::Position> enemy_bots;

  // Sparse: only tiles carrying a needed, non-empty resource.
  std::unordered_map<json::Position, std::vector<json::ResourceChunk>>
      resource_tiles;

  // Every non-traversable tile is a mineable resource (terrain is always
  // traversable), so "walls" are never permanent — we can dig through them.
  // For each known blocked tile, the resource to mine to clear it (the chunk
  // with the most mass). Drives dig-through pathing (see commander TryDig).
  std::unordered_map<json::Position, json::ResourceChunk> blockers;

  std::unordered_map<ResourceId, int> quota_required;
  // Mineable raw resources we record on the map (set once at startup). Drives
  // resource_tiles ingestion in place of quota_required (Run 2).
  std::unordered_set<ResourceId> tracked_resources;
  std::unordered_map<JobId, json::JobUpdate> jobs;
  // Scan centers the server rejected as out-of-range (see MarkScanUnreachable).
  std::unordered_set<json::Position> scan_unreachable_;

private:
  void IngestBots(const std::vector<json::BotUpdate> &updates) {
    for (const auto &u : updates) {
      if (our_player_id != 0 && u.player_id != our_player_id) {
        enemy_bots[u.id] = u.position;
        continue;
      }
      BotState &state = our_bots[u.id];
      state.position = u.position;
      state.variant = u.variant;
      state.energy = u.current_energy;
      state.job_id = u.current_job_id;
      state.cargo = u.cargo;
      state.server_busy = false; // fresh server truth — clear the transient flag
      if (u.variant == json::Variant::kFactoryBot) {
        if (std::find(factory_ids.begin(), factory_ids.end(), u.id) ==
            factory_ids.end())
          factory_ids.push_back(u.id);
        if (assembler_id == 0)
          assembler_id = u.id; // first factory seen = the assembler (stable)
      }
    }
    // The assembler is authoritative for win/crafting accounting. Derive its
    // tracked fields from our_bots (its cargo persists across delta updates).
    if (assembler_id != 0 && our_bots.count(assembler_id)) {
      factory_id = assembler_id;
      factory_pos = our_bots[assembler_id].position;
      factory_cargo = our_bots[assembler_id].cargo;
    }
  }

  void IngestLand(const std::vector<json::LandUpdate> &updates) {
    for (const auto &land : updates) {
      if (!InBounds(land.position.x, land.position.y))
        continue;
      size_t i = Idx(land.position.x, land.position.y);
      known_[i] = 1;
      traversable_[i] = land.is_traversable ? 1 : 0;
      terrain_[i] = land.terrain_id;
      // A revealed traversable tile cannot still be a learned wall.
      if (land.is_traversable)
        blocked_[i] = 0;

      // Track the resource to mine to clear a blocked tile (dig-through).
      if (!land.is_traversable) {
        json::ResourceChunk top{0, 0};
        for (const auto &r : land.resources)
          if (r.amount > top.amount)
            top = r;
        if (top.amount > 0)
          blockers[land.position] = top;
        else
          blockers.erase(land.position);
      } else {
        blockers.erase(land.position);
      }

      std::vector<json::ResourceChunk> needed;
      for (const auto &r : land.resources)
        if (r.amount > 0 && tracked_resources.count(r.id))
          needed.push_back(r);
      if (!needed.empty())
        resource_tiles[land.position] = std::move(needed);
      else
        resource_tiles.erase(land.position);
    }
  }

  void IngestJobs(const std::vector<json::JobUpdate> &updates) {
    // Preserve the first terminal status. The server may send a final
    // kCompleted after a cancellation for the same job id; last-write-wins
    // would erase the cancellation reason that the commander needs.
    for (const auto &j : updates) {
      auto it = jobs.find(j.id);
      if (it != jobs.end() && IsTerminal(it->second.status))
        continue;
      jobs[j.id] = j;
    }
  }

  static bool IsTerminal(json::JobStatus s) {
    return s == json::JobStatus::kCompleted ||
           s == json::JobStatus::kCancelledInsufficientEnergy ||
           s == json::JobStatus::kCancelledPathBlocked ||
           s == json::JobStatus::kCancelledBotMovedTooFar ||
           s == json::JobStatus::kCancelled;
  }

  json::MapConfig config_;
  Kilometer max_x_{0};
  Kilometer max_y_{0};
  size_t cells_{0};
  uint64_t update_seq_{0}; // monotonic server-update counter (coarse clock)

  std::vector<uint8_t> known_;       // 1 = revealed
  std::vector<uint8_t> traversable_; // valid where known_
  std::vector<uint8_t> blocked_;     // learned walls (path-blocked inference)
  std::vector<TerrainId> terrain_;   // valid where known_
};

} // namespace miningbots::client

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
  }

  void Ingest(const json::Update &update) {
    if (our_player_id == 0)
      our_player_id = update.player_id;
    IngestBots(update.bot_updates);
    IngestLand(update.land_updates);
    IngestJobs(update.job_updates);
  }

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

  bool InScanRange(json::Position from, json::Position center) const {
    int d = config_.action_scan_max_distance;
    int dx = (int)from.x - (int)center.x;
    int dy = (int)from.y - (int)center.y;
    return dx * dx + dy * dy <= d * d;
  }

  // -------- accessors -----------------------------------------------------

  const json::MapConfig &config() const { return config_; }
  Kilometer max_x() const { return max_x_; }
  Kilometer max_y() const { return max_y_; }

  // -------- public data ---------------------------------------------------

  PlayerId our_player_id{0};
  BotId factory_id{0};
  json::Position factory_pos{0, 0};
  std::vector<json::ResourceChunk> factory_cargo;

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
  std::unordered_map<JobId, json::JobUpdate> jobs;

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
      if (u.variant == json::Variant::kFactoryBot) {
        factory_id = u.id;
        factory_pos = u.position;
        factory_cargo = u.cargo;
      }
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
        if (r.amount > 0 && quota_required.count(r.id))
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

  std::vector<uint8_t> known_;       // 1 = revealed
  std::vector<uint8_t> traversable_; // valid where known_
  std::vector<uint8_t> blocked_;     // learned walls (path-blocked inference)
  std::vector<TerrainId> terrain_;   // valid where known_
};

} // namespace miningbots::client

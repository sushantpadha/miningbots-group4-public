// NOTE: textual fragment #included INSIDE class Commander (see commander.h).
// Pure relocation from the old monolith — no logic change. Swap this file
// to try a different approach for: Delivery routing (MakeDelivering/MakeDeliveringTo)

  std::optional<IntentDelivering> MakeDelivering(BotId id, const BotState &state,
                                                 const World &world,
                                                 const Nav &nav) const {
    if (world.factory_id == 0)
      return std::nullopt;
    // Advanced miners carry the scarce Silicon — always home it to the ASSEMBLER
    // so the Silicon-dependent finals (Circuit/Reactor/Rocket) get concentrated
    // there.
    BotId dest_id = world.assembler_id ? world.assembler_id : world.factory_id;
    json::Position dest_pos = world.factory_pos;
    if (auto it = world.our_bots.find(dest_id); it != world.our_bots.end())
      dest_pos = it->second.position;
    if (state.variant != json::Variant::kAdvancedMinerBot) {
      // Deliver the WHOLE mixed load to the NEAREST factory. The refinery
      // stations out among the mining demand, so miners working near it feed it
      // the full raw mix — crucially the Adamantite its Steel needs, which the
      // old dominant-raw routing never steered to it (Granite dominated every
      // load, so the trace Adamantite rode along to wherever Granite went and the
      // refinery starved). Nearest-factory also splits the Steel/Composite
      // crafting load across both factories with the least travel — addressing
      // both the idle-refinery and the miners-move-too-much problems at once.
      if (world.factory_ids.size() > 1 && params_.colocate_factories) {
        // exp8: factories are STACKED — distance ties everywhere, so route the
        // raw load to the one holding the LEAST cargo. That balance-feeds both
        // so both keep crafting Steel/Composite in parallel (delivering only to
        // the assembler leaves the refinery starved → refCraft=0, the exp4 bug).
        int best_load = 1 << 30;
        for (BotId fid : world.factory_ids) {
          auto it = world.our_bots.find(fid);
          if (it == world.our_bots.end())
            continue;
          int load = TotalCargo(it->second);
          if (load < best_load) {
            best_load = load;
            dest_id = fid;
            dest_pos = it->second.position;
          }
        }
      } else if (world.factory_ids.size() > 1) {
        double best = std::hypot((double)state.position.x - dest_pos.x,
                                 (double)state.position.y - dest_pos.y);
        for (BotId fid : world.factory_ids) {
          auto it = world.our_bots.find(fid);
          if (it == world.our_bots.end())
            continue;
          double d = std::hypot((double)state.position.x - it->second.position.x,
                                (double)state.position.y - it->second.position.y);
          if (d < best) {
            best = d;
            dest_id = fid;
            dest_pos = it->second.position;
          }
        }
      }
      // A nearer hauler with spare room is an even better mobile depot.
      double dest_d = std::hypot((double)state.position.x - dest_pos.x,
                                 (double)state.position.y - dest_pos.y);
      for (const auto &[bid, st] : world.our_bots) {
        if (st.variant != json::Variant::kHaulerBot)
          continue;
        if (TotalCargo(st) >= world.CargoCapacity(st.variant))
          continue;
        double d = std::hypot((double)state.position.x - st.position.x,
                              (double)state.position.y - st.position.y);
        if (d < dest_d) {
          dest_d = d;
          dest_id = bid;
          dest_pos = st.position;
        }
      }
    }
    return MakeDeliveringTo(id, state, world, nav, dest_id, dest_pos);
  }

  std::optional<IntentDelivering>
  MakeDeliveringTo(BotId id, const BotState &state, const World &world,
                   const Nav &nav, BotId dest_id, json::Position dest_pos) const {
    if (dest_id == 0)
      return std::nullopt;
    IntentDelivering d;
    d.factory_id = dest_id;
    d.factory_pos = dest_pos;
    int xfer_dist = world.config().action_transfer_max_distance;
    if (detail::WithinDist(state.position, dest_pos, xfer_dist)) {
      d.sub = IntentDelivering::Sub::NeedToPick;
      SPDLOG_INFO("commander: bot {} → Delivering to {} (adjacent)", id, dest_id);
      return d;
    }
    static const int dx[] = {1, -1, 0, 0};
    static const int dy[] = {0, 0, 1, -1};
    std::optional<json::Position> approach;
    int best_d = std::numeric_limits<int>::max();
    for (int k = 0; k < 4; ++k) {
      json::Position p{(Kilometer)(dest_pos.x + dx[k]),
                       (Kilometer)(dest_pos.y + dy[k])};
      if (!world.InBounds(p.x, p.y) || !nav.reached(p))
        continue;
      int dd = nav.steps_to(p);
      if (dd < best_d) {
        best_d = dd;
        approach = p;
      }
    }
    if (!approach)
      return std::nullopt;
    d.route = BuildMovementPlan(nav, *approach, world);
    if (d.route.empty())
      return std::nullopt;
    d.sub = IntentDelivering::Sub::Moving;
    SPDLOG_INFO("commander: bot {} → Delivering to {} via ({},{}) {} segs", id,
                dest_id, approach->x, approach->y, d.route.segments.size());
    return d;
  }


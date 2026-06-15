# Code structure (post-refactor 2026-06-14)

Pure structural reorganization — **no behaviour change** (verified: 46/46 unit
tests pass identically before and after, `mb-client` builds and plays). The goal:
isolate each decision so an alternate approach can be dropped in without touching
the rest.

## Layout

```
include/
  core/                  approach-agnostic shared state + types
    world.h  pathing.h  base_types.h  utils.h  random_generators.h
  strategy/              the brain
    commander.h          orchestrator: ctor, Tick loop, MineTarget, members,
                         phase machine, goal-selection dispatch, reservations,
                         cancellation, spatial centroids, small helpers
    strategy.h  strategy_params.h  production.h
    intent/
      intent_types.h     Step + Intent structs + the Intent variant (pure data)
      bot_intent.h       the executor: detail helpers + Execute* + ExecuteIntent
    planning/
      build_order.inc    WantBuild, fleet/factory targets, funding, build EV
    crafting/
      craft_scheduler.inc  PickCraftRecipe, CraftToProduce, FinalReserve, banking
      refinery.inc         refinery craft/feed/station (extra factories)
      silicon_free.inc     IsSiliconFreeCraft + RefineryFeedRaws
    mining/
      mine_priority.inc   PriorityResource, ScarceResources
      mine_select.inc     FindMineTarget, TryMine, TryDig
    routing/
      delivery.inc        MakeDelivering, MakeDeliveringTo
    scanning/
      scout.inc           MakeScouting
      scan_score.inc      ScarceFrontier, BestScanCenter
  json/  base_client/  client/   unchanged plumbing (DTOs, transport, ws)
```

## The `.inc` fragment technique (why no logic changed)

`Commander` is one header-only class with shared private state. To split it
without duplicating signatures or risking a logic edit, each cohesive method
group was **cut verbatim** into a `*.inc` file and `#include`d back **inside the
class body** at its original position:

```cpp
class Commander {
  ...
  #include "build_order.inc"      // <- method definitions, textually inlined
  #include "craft_scheduler.inc"
  #include "mine_select.inc"
  ...
private:
  StrategyParams params_; ...      // state stays declared here
};
```

The fragments are plain method definitions (no `#pragma once`, no namespace —
they live in class scope). Every module folder is on the CMake include path
(`MB_INCLUDE_DIRS`), so the bare `#include "x.inc"` resolves wherever the file
lives. This is pure textual relocation: the compiler sees the exact same class
it saw before.

## How to try a different approach for one piece

To A/B an alternate crafting scheduler (say):

1. Copy `crafting/craft_scheduler.inc` → `craft_scheduler_greedy.inc`, edit the
   logic there.
2. In `commander.h`, swap the include:
   `#include "craft_scheduler.inc"` → `#include "craft_scheduler_greedy.inc"`.
3. Rebuild, run `tools/batch.sh`, compare with `tools/compare.py`.

Same pattern for `mine_select`, `delivery`, `build_order`, `scout`,
`scan_score`, `refinery`. The intent executor swaps at the file level
(`intent/bot_intent.h`); the data vocabulary (`intent/intent_types.h`) stays put
so a new executor can reuse it.

`commander.h` keeps the *glue* (Tick loop, phase machine, goal dispatch,
reservations) — the parts that coordinate modules rather than embody a strategy.
```
commander.h: 1769 → 817 lines; the other 952 lines moved into 9 module fragments.
```

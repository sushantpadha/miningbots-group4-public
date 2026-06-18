# Scout Steal Extension

With this extension active, a disruptor blast leaves an enemy **Factory Bot** briefly vulnerable, and your **Scout** can dash in to `/steal` cargo from it. It turns the Disruptor from a pure energy-denial tool into the opening move of a raid.

## How It Works

1. A **Disruptor** detonates near an enemy **Factory Bot** (see the `/explode` action in [Bot Specialization](bot-specialization.md)). As with any bot, the blast sets the factory's energy to zero — but it *also* marks the factory as **disrupted**, recording the time of the blast.
2. For the next `action_steal_window` (default **5 seconds**), the factory is vulnerable. A friendly **Scout** within range can `/steal` resources straight out of its cargo.
3. Once the window expires, the factory is safe again and steals fail. Each fresh disruptor blast re-opens the window.

The steal resolves **instantly** — there is no job to wait on, unlike `/transfer`.

## Scouting the Target First

You cannot steal what you cannot see. Before raiding, **`/scan` over the enemy Factory** to learn what it is holding.

A scan reveals every bot inside the scanned area — your bots *and* opponents' — in the `bot_updates` you receive over your websocket. Each `BotUpdate` includes that bot's full **`cargo`** (a list of `{ id, amount }` chunks). So a Scout (which has the largest scan radius and range of any bot) that scans an opponent's Factory immediately learns its complete inventory: exactly which resources are sitting there and how much of each.

Use that to decide whether a factory is worth raiding and which resource to take. For example, after scanning you might receive:

```json
{
  "id": 88112299,
  "player_id": 4042001135,
  "variant": "kFactoryBot",
  "current_energy": 1000,
  "cargo": [
    { "id": 10, "amount": 18 },
    { "id": 6, "amount": 240 }
  ]
}
```

That tells you this enemy factory is hoarding 18 Rocket Parts (id 10) and 240 Steel (id 6) — so target `id: 10` with your `/steal` to grab the high-value goods first.

Scans go stale: the `cargo` you saw is only a snapshot from when you scanned. The opponent may craft, transfer, or trade in the meantime, so re-scan if you need a fresh picture before committing.

## Steal Endpoint

```text
POST /steal?request=<ActionStealRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966,
  "target_id": 88112299,
  "target_chunk": { "id": 6, "amount": 60 }
}
```

| Field | Meaning |
| --- | --- |
| `bot_id` | Your **Scout** doing the stealing. |
| `target_id` | The enemy **Factory Bot** to steal from. |
| `target_chunk` | The resource `id` to take and the maximum `amount` you want this steal. |

On success the resources move from the factory's cargo into your Scout's cargo and the Scout's energy is reduced by `action_steal_energy`. The response is a success with job id `0` (the steal is instant, so there is no job to poll).

## Requirements and Limits

A steal succeeds only when **all** of the following hold:

- `bot_id` is a **Scout** that you own.
- The Scout has at least `action_steal_energy` energy (default **100**).
- `target_id` is a **Factory Bot** owned by **another player** (you cannot steal from your own factory).
- The Factory was caught in a disruptor blast within the last `action_steal_window` (default **5,000,000 µs = 5 s**).
- The Scout is within `action_steal_max_distance` tiles of the Factory (default **1**).

The amount actually taken is the **smallest** of:

- `action_steal_amount` (the per-steal cap, default **60 kg**),
- the `amount` in your `target_chunk`,
- the Scout's **remaining cargo capacity**,
- what the Factory actually holds of that resource.

If the Scout's cargo is already full you get `kCargoCapacityExceeded` and nothing is taken.

## Error Codes

| Error | Cause |
| --- | --- |
| `kFactoryNotRecentlyDisrupted` | The factory was never disrupted, or the `action_steal_window` has already expired. |
| `kInvalidActionForThisBotVariant` | `bot_id` is not a Scout, or `target_id` is not a Factory (or specialized bots are disabled at runtime). |
| `kInvalidPlayerId` | The target factory is your own, or ownership/key checks failed. |
| `kNotEnoughEnergy` | The Scout has less than `action_steal_energy`. |
| `kTargetPositionNotWithinRange` | The Scout is farther than `action_steal_max_distance` from the factory. |
| `kCargoCapacityExceeded` | The Scout's cargo is full. |
| `kBotAlreadyHasJob` | The Scout is busy with another action. |
| `kInvalidBotId` | The scout or target bot id does not exist. |
| `kResourceIdNotFound` | The factory holds none of the requested resource. |

## Offloading Stolen Goods

A Scout carries little (see its `cargo_capacity` in `variant_configs`), so after a raid it usually needs to hand off the loot. Use the existing `/transfer` endpoint: a Scout can transfer goods to any bot you own, including a **Hauler** (large cargo) or **another Scout**. A common pattern is Scout steals → transfers to a waiting Hauler → Hauler carries the haul home.

## What Your Bot Should Do

Read these values from `/map_config`; do not hardcode them. A typical raid loop:

0. `/scan` over the enemy Factory to read its inventory (see [Scouting the Target First](#scouting-the-target-first)) and pick the most valuable resource to take.
1. Move a Disruptor next to an enemy Factory and `/explode`.
2. Have a Scout already nearby (or move it in fast — Scouts are double-speed) before the window closes.
3. `/steal` the most valuable resource the factory holds, repeating while the window lasts and the Scout has cargo room and energy.
4. `/transfer` the loot to a Hauler or back to base.

## Strategy Notes

The steal window is short, so the raid must be coordinated: the Disruptor opens the breach and the Scout has to be in position immediately. Remember the blast also zeroes the energy of *your* bots in range — a Scout that was sitting on top of the factory during detonation will have to recharge before it can steal, so stage it just outside the blast and move in after.

Stealing is most powerful against a factory hoarding finished goods (e.g. Rocket Parts or high-value intermediates) — a single successful raid can swing a match. Defenders should keep finished goods spread across multiple factories, or escort vulnerable factories so a Disruptor can never get close.

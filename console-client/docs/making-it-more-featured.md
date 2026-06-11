# What's New In Run 2

Run 2 adds new resources, a crafting system, a new win condition, specialized bot variants, and two new action endpoints. Your client should read all rules from `/map_config` as before; do not hardcode resource counts, win conditions, bot stats, or variant lists.

## New Resources

The map now has six raw resources instead of four. Two new raw resources spawn alongside the originals:

| Resource id | Name | Mine interval | Mine energy | Mine amount | Rarity | Mine tier |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 4 | Copper | 400000 us | 200 | 20 | 0.3 | 1 |
| 5 | Silicon | 800000 us | 400 | 20 | 0.3 | 2 |

Copper mines like Vibranium. Silicon mines like Adamantite (slower, more energy).

Each resource now has a `mine_tier` field in `resource_configs`. All base resources are tier 1. Silicon is tier 2 and can only be mined by bots whose variant has `can_mine_tier2: true` (see [Bot Variants](#bot-variants) below). Attempting to mine a tier-2 resource with a standard Mining Bot returns `kInvalidActionForThisBotVariant`.

Five intermediates also appear in `resource_configs` with `rarity: 0`. These cannot be mined from the map; they are produced by crafting:

| Resource id | Name | Type |
| ---: | --- | --- |
| 6 | Steel | Intermediate |
| 7 | Circuit | Intermediate |
| 8 | Composite | Intermediate |
| 9 | Reactor Core | Intermediate |
| 10 | Rocket Part | Finished good |

Your client should use the full `resource_configs` list from `/map_config` to look up resource names by id.

## Crafting

Factory bots can now craft intermediate items and finished goods. A new `/craft` endpoint accepts craft requests:

```text
POST /craft?request=<ActionCraftRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966,
  "recipe_id": 0
}
```

`recipe_id` is the index into the `craft_recipes` array from `/map_config`. Only factory bots can craft.

### Recipes

The server publishes available recipes in `/map_config` as `craft_recipes`. Each recipe lists its inputs, output, energy cost, and processing time:

| Recipe id | Name | Inputs | Output (id) | Energy | Time |
| ---: | --- | --- | ---: | ---: | ---: |
| 0 | Steel | 3 Granite + 1 Adamantite + 1 Copper | 6 | 200 | 200000 us |
| 1 | Circuit | 2 Vibranium + 1 Granite + 1 Silicon | 7 | 200 | 400000 us |
| 2 | Composite | 2 Steel + 1 Vibranium | 8 | 300 | 200000 us |
| 3 | Reactor Core | 1 Adamantite + 1 Unobtanium + 1 Silicon | 9 | 500 | 1200000 us |
| 4 | Rocket Part | 2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core | 10 | 800 | 2000000 us |

Composite and Reactor Core require intermediates as inputs, so you must craft those first. Rocket Parts require all four intermediates.

### Craft Behavior

When the server accepts a `/craft` request:

1. Input resources and energy are consumed immediately from the factory bot.
2. A craft job is created. The job's action is `kCraft`.
3. When the job completes, the output item is added to the factory bot's cargo.

If the factory bot already has an active craft job, new craft requests are queued and start automatically when the current craft finishes. Resources and energy are consumed upfront for queued crafts as well.

A factory cannot perform other actions (move, scan, build) while it has an active craft job. When the queue empties and the last craft completes, the factory becomes idle again.

If the factory does not have enough input resources or energy, the request is rejected with `kNotEnoughResources` or `kNotEnoughEnergy`.

### Craft Error Codes

| Error | Meaning |
| --- | --- |
| `kInvalidRecipeId` | The `recipe_id` does not refer to a valid entry in `craft_recipes`. |
| `kNotEnoughResources` | The factory bot does not have the required input resources. |
| `kNotEnoughEnergy` | The factory bot does not have enough energy. |
| `kInvalidActionForThisBotVariant` | The bot is not a factory bot. |

## Win Condition: Rocket Parts

The win condition has changed. Instead of collecting raw resources, the new goal is to hold a quota of **Rocket Parts** in any single factory bot. Read the active quota from `win_condition` in `/map_config` as before.

To produce one Rocket Part, you need the full supply chain:

```
Raw resources per Rocket Part:
  13 Granite, 5 Adamantite, 1 Unobtanium, 3 Vibranium, 4 Copper, 2 Silicon

Intermediate crafts:
  2x Steel   (each: 3 Granite + 1 Adamantite + 1 Copper)  [used directly in Rocket Part]
  2x Steel   (each: 3 Granite + 1 Adamantite + 1 Copper)  [used inside Composite]
  1x Circuit  (2 Vibranium + 1 Granite + 1 Silicon)
  1x Composite (2 Steel + 1 Vibranium)
  1x Reactor Core (1 Adamantite + 1 Unobtanium + 1 Silicon)

Final craft:
  1x Rocket Part (2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core)
```

## Bot Variants

Bots now have variant-specific stats. The server publishes a `variant_configs` array in `/map_config`. Each entry defines the stats for one variant. Use these values instead of assuming all bots are identical.

| Variant | Cargo (kg) | Speed | Can mine | Can mine tier 2 | Scan radius | Scan max dist | Buff radius | Mine speed mult | Blast radius | Aim radius |
| --- | ---: | ---: | :---: | :---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Factory Bot | unlimited | 1x | no | no | - | - | - | - | - | - |
| Mining Bot | 100 | 1x | yes | no | 2 | 7 | - | - | - | - |
| Advanced Miner | 100 | 1x | yes | yes | 2 | 7 | - | - | - | - |
| Hauler | 2000 | 1x | no | no | - | - | - | - | - | - |
| Scout | 0 | 2x | no | no | 4 | 15 | 2 | 2x | - | - |
| Disruptor | 0 | 2x | no | no | - | - | - | - | 3 | 3 |

A `-` means the stat does not apply to that variant; the value will be `0` in the config.

Key stat rules:

- **cargo_capacity**: `-1` means unlimited. When a bot's cargo reaches its capacity, mining stops automatically and new mine requests are rejected with `kCargoCapacityExceeded`. Transfers into a full bot also stop early.
- **speed_multiplier**: Multiplies the base terrain move speed. A value of `2.0` means the bot moves twice as fast.
- **can_mine / can_mine_tier2**: Whether the bot can mine at all, and whether it can mine tier-2 resources.
- **scan_radius / scan_max_distance**: When non-zero, overrides the global `action_scan_radius` and `action_scan_max_distance` for that variant.
- **buff_radius / mine_speed_multiplier**: Scouts provide a mining buff. Any friendly Mining Bot or Advanced Miner within `buff_radius` tiles of a Scout mines at `mine_speed_multiplier` times normal speed.
- **blast_radius / aim_radius**: Disruptor detonation stats. See [Explode](#explode) below.

### Mining Bot

Mining Bots now have a cargo capacity of 100 kg. Plan for frequent transfers back to a factory or Hauler.

### Advanced Miner

Functions identically to a Mining Bot but can mine tier-2 resources (such as Silicon). This is the only way to harvest Silicon.

### Hauler

A transport-only bot with 2,000 kg cargo. Cannot mine. Use Haulers to shuttle resources between miners and factories.

### Scout

Moves at double speed with no cargo and no mining ability. Has an enhanced scan radius (4 tiles, max distance 15). Provides a passive mining buff: friendly miners within 2 tiles mine at double speed.

### Disruptor

Moves at double speed with no cargo and no mining ability. Its purpose is the `/explode` action.

## Building Specialized Bots

Build any variant using the existing `/build_bot` endpoint. Include a `variant` field in the request:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966,
  "variant": "kAdvancedMinerBot"
}
```

Valid variant values: `"kMiningBot"`, `"kFactoryBot"`, `"kAdvancedMinerBot"`, `"kHaulerBot"`, `"kScoutBot"`, `"kDisruptorBot"`.

Each variant has its own build cost, energy, and build time. Look up build costs in `action_buildbot_resource_cost` from `/map_config` by variant name. Per-variant build energy and build time come from the variant's entry in `variant_configs`; when a variant's `build_energy` or `build_time` is `0`, the global `action_buildbot_energy` and `action_buildbot_interval` are used instead.

| Variant | Resource cost | Build energy | Build time |
| --- | --- | ---: | ---: |
| Mining Bot | 50 Vibranium | 1000 | 1024000 us |
| Factory Bot | 400 Vibranium + 50 Adamantite | 1000 | 1024000 us |
| Advanced Miner | 10 Steel + 10 Composite | 1000 | 1024000 us |
| Hauler | 10 Steel + 5 Circuit | 1500 | 1500000 us |
| Scout | 4 Steel | 500 | 800000 us |
| Disruptor | 4 Steel + 2 Circuit | 400 | 1000000 us |

Specialized bot build costs use intermediates (Steel, Circuit, Composite), so you must craft those before building.

## Explode

Disruptors have a unique action:

```text
POST /explode?request=<ActionExplodeRequest JSON>
```

Request shape:

```json
{
  "game_id": 1477870032,
  "player_id": 959957498,
  "player_key": 716811849,
  "bot_id": 1312536966
}
```

The `bot_id` must refer to a Disruptor. On detonation:

1. The server creates an explode job with a short fuse time.
2. When the job completes, every bot (yours and opponents') within `blast_radius` tiles has its energy set to 0.
3. The Disruptor is destroyed and removed from your bot list.

The Disruptor must have at least `action_explode_minimum_energy` energy to detonate. The energy cost is `action_explode_energy_per_radius * blast_radius`. Both values come from `/map_config`.

| Error | Meaning |
| --- | --- |
| `kInvalidActionForThisBotVariant` | The bot is not a Disruptor. |
| `kNotEnoughEnergy` | The Disruptor does not have enough energy to detonate. |

## Updated /map_config Response

The `/map_config` response now includes additional fields. A trimmed example of the new fields:

```js
{
  // ... existing fields from Run 1 ...

  "resource_configs": [
    // ids 0-3: same base resources, now with "mine_tier": 1
    // id 4: Copper (mine_tier 1)
    // id 5: Silicon (mine_tier 2)
    // ids 6-9: intermediates (rarity 0, not minable)
    // id 10: Rocket Part (rarity 0, not minable)
  ],

  "win_condition": [
    { "id": 10, "amount": 20 }       // Rocket Parts to win
  ],

  "craft_recipes": [                  // Crafting recipes. recipe_id is the index.
    {
      "name": "Steel",
      "output_id": 6,
      "output_amount": 1,
      "inputs": [
        { "id": 0, "amount": 3 },    // Granite
        { "id": 2, "amount": 1 },    // Adamantite
        { "id": 4, "amount": 1 }     // Copper
      ],
      "craft_energy": 200,
      "craft_time": 200000
    }
    // ... more recipes
  ],

  "action_buildbot_resource_cost": {
    "kMiningBot": [{ "id": 1, "amount": 50 }],
    "kFactoryBot": [{ "id": 1, "amount": 400 }, { "id": 2, "amount": 50 }],
    "kAdvancedMinerBot": [{ "id": 6, "amount": 10 }, { "id": 8, "amount": 10 }],
    "kHaulerBot": [{ "id": 6, "amount": 10 }, { "id": 7, "amount": 5 }],
    "kScoutBot": [{ "id": 6, "amount": 4 }],
    "kDisruptorBot": [{ "id": 6, "amount": 4 }, { "id": 7, "amount": 2 }]
  },

  "variant_configs": [                // Per-variant stats.
    {
      "variant": "kMiningBot",
      "cargo_capacity": 100,
      "speed_multiplier": 1.0,
      "can_mine": true,
      "can_mine_tier2": false,
      "scan_radius": 2,
      "scan_max_distance": 7,
      "buff_radius": 0,
      "mine_speed_multiplier": 1.0,
      "blast_radius": 0,
      "aim_radius": 0,
      "build_energy": 0,
      "build_time": 0
    }
    // ... more variants
  ],

  "action_explode_interval": 32000,
  "action_explode_minimum_energy": 200,
  "action_explode_energy_per_radius": 300
}
```

## New Error Codes

| Error | Meaning |
| --- | --- |
| `kInvalidRecipeId` | The `recipe_id` in a `/craft` request does not refer to a valid recipe. |
| `kCargoCapacityExceeded` | The bot's cargo is at its variant's capacity limit. |

These are in addition to the error codes listed in the initial participant pack.

## Strategy Notes

Victory is no longer about mining speed alone. You need a supply chain:

1. **Mine** raw resources across six types, including tier-2 Silicon which requires an Advanced Miner.
2. **Transfer** raw materials to a factory bot. Mining Bots now fill up at 100 kg, so plan frequent transfers or build Haulers.
3. **Craft** intermediates in order: Steel and Circuits first, then Composite and Reactor Core, then Rocket Parts.
4. **Build** specialized bots as your factory accumulates intermediates. Scouts are cheap and double nearby mining speed. Haulers solve the cargo-capacity bottleneck.

Factory throughput is the main bottleneck. Each craft takes real time and a factory can only process one at a time (though the queue handles sequencing for you). Consider building multiple factories to parallelize crafting.

Disruptors are a tactical tool. Detonation affects your own bots too, so position carefully. A well-timed Disruptor can cripple an opponent's mining cluster by zeroing everyone's energy.

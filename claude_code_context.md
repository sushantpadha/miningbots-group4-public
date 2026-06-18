# Claude Code Context For MiningBots Slides

Use this as supporting context with:

- `presentation_prep.md`: slide narrative and speaker-note intent.
- `helpers.md`: calculation tables, fair-price model, and architecture details.
- `docs/game.md`, `docs/map_config.md`, `docs/trade_config.md`: authoritative game rules/config.

Goal for Claude: generate accurate professional slides without inventing game mechanics, code architecture, or metrics.

## Non-Negotiable Game Facts

- Game: MiningBots Challenge, team Resurrection.
- Map snapshot: 100 x 100.
- Win condition: one factory bot holds 20 Rocket Parts (`id=10`).
- Cargo across factories does not pool.
- Starting fleet is usually 1 factory + 2 miners; trust websocket state over assumption.
- Game is real-time, not turn-based.
- One job per bot; do not issue another action while `current_job_id != 0`.
- Websocket updates are partial; missing object means unchanged.
- Server state is authoritative.
- Resource tiles block movement until mined empty.
- Movement can fail if path hits blocked tiles.
- Granite (`id=0`) is currency.
- Factory bots craft, build, and trade.
- Factory bots do not increase holding cap.
- Holding cap = 200 + 150 per non-factory bot.
- Holding tax counts cargo + escrowed resources.
- Holding tax reduces energy regeneration by 20 per 20% over cap.
- Market maker starts after ~30 seconds and refreshes every ~10 seconds.
- Market maker has a ladder; aggressive bids can be filled by refresh.
- `/trades` gives public book events; own holdings should be trusted only from `/update` cargo.

## Current Resource / Recipe Facts

Resource ids:

- `0` Granite
- `1` Vibranium
- `2` Adamantite
- `3` Unobtanium
- `4` Copper
- `5` Silicon
- `6` Steel
- `7` Circuit
- `8` Composite
- `9` Reactor Core
- `10` Rocket Part

Craft chain:

```text
Steel -> Circuit + Composite -> Reactor Core -> Rocket Part
```

Rocket Part recipe:

```text
2 Steel + 1 Composite + 1 Circuit + 1 Reactor Core
```

Raw per Rocket Part from current map config:

```text
27 Granite
15 Vibranium
10 Adamantite
4 Unobtanium
40 Copper
20 Silicon
```

Raw for 20 Rocket Parts:

```text
540 Granite
300 Vibranium
200 Adamantite
80 Unobtanium
800 Copper
400 Silicon
```

Important bottleneck:

- Silicon is tier 2 and requires an AdvancedMinerBot.
- This makes buying Silicon-linked intermediates attractive in the trade strategy.

## Market / Calculation Context

Use `helpers.md` as the detailed calculation source.

Core slide-friendly numbers:

- Estimated fair/component cost for 1 Rocket Part: roughly 700-990 Granite-equivalent depending on explanation model.
- Presentation simplification: use ~990 Granite-equivalent as the operational target to get first Rocket Part inputs.
- Rocket Part market seed price: 600,000 Granite.
- Market delta in helper table: Rocket Part fair value 699.20 vs market 600,000, roughly +85,712%.

Do not overfit the exact fair-price model on slides. The message is:

```text
~990 Granite-equivalent -> first Rocket Part -> ~600K Granite -> final inputs
```

Useful calculation points from `helpers.md`:

- Granite fair price is 1 by definition.
- Vibranium fair price is 3.93, market 7.
- Adamantite fair price is 6.51, market 11.
- Unobtanium fair price is 8.62, market 24.
- Silicon fair price is 7.66, market 16, with extra practical premium because it needs AdvancedMinerBot.
- Composite is slightly cheap versus fair value; most other intermediates are expensive versus fair value.
- Rocket Part price is absurdly high relative to inputs.

Slide interpretation:

- Rare resources can act like dense cash storage.
- The first Rocket Part is a liquidity event, not progress toward 20.
- Normal mining optimizations cannot catch a 600K-vs-1K order-of-magnitude opportunity.

## Strategy Summary

High-level strategy:

1. Mine enough Granite-equivalent capital before/around market open.
2. Prefer rare/dense raw resources when they convert faster into market value than plain Granite.
3. Buy direct intermediates for 1 Rocket Part.
4. Craft 1 Rocket Part.
5. Sell that Rocket Part around the 600K market price.
6. Use proceeds to buy final Rocket Part intermediates.
7. Manage holding tax by building useful non-factory bots / dumping excess Granite into needed resources.
8. Craft and hold final Rocket Parts in one factory.

Important final-factory point:

- Final strategy is single-factory final assembly/holding.
- Do not describe final win as pooling across factories.
- Do not say final strategy depends on two factories.
- Extra-factory experiments can be discussed as a design question tested and deprioritized.

## Implemented Code Architecture

Language: C++.

Main components:

- `client_main.cc`
  - Joins game.
  - Loads map/trade config.
  - Subscribes to `/update`.
  - Subscribes to `/trades` when trading mode is enabled.
  - Owns process setup and websocket callbacks.

- `Strategy`
  - Main switchboard.
  - Always ingests server update into `World`.
  - Uses baseline `Commander` unless trade mode is enabled.
  - Uses `TradeCommander` in bigtrader/trading mode.

- `World`
  - Authoritative local mirror of visible server state.
  - Tracks own bots, factory cargo, positions, jobs, known resources, terrain, blocked cells, enemies, quota.
  - Uses flat arrays for grid state on the 100 x 100 map.
  - Treats server updates as truth.

- `Market`
  - Event-driven order book from `/trades`.
  - Tracks live orders by order id.
  - Exposes best bid/ask and fillable quantities.
  - Mutex-guarded because `/trades` and `/update` callbacks run on different threads.
  - Public market feed does not identify order ownership; own fills are confirmed through `/update` cargo.

- `TradeCommander`
  - Bigtrader strategy brain.
  - Phase machine:

```text
Ramp -> FirstRp -> Sell -> BuyInputs -> Dump -> Final
```

Phase meanings:

- `Ramp`: mine tier-1 raws, build a few miners if useful, raise holding cap.
- `FirstRp`: sell mined raws for Granite and buy missing inputs for one Rocket Part.
- `Sell`: sell the first Rocket Part for around 600K Granite.
- `BuyInputs`: buy final input kit.
- `Dump`: clear excess Granite / escrow by posting a bid the market maker crosses.
- `Final`: craft Rocket Parts to win quota in the assembler factory.

Important implementation detail:

- The code comments say v1 scope is single-factory final.
- Two-factory parallel assembly was a possible next increment, not the final slide claim.

- `Intent` / `ExecuteIntent`
  - Action boundary for move, mine, deliver, scout.
  - Sends one HTTP action.
  - Records real job id.
  - Waits for async completion.
  - Handles energy waiting and blocked path learning.

## Engineering Design Points For Slides

Good slide-level claims:

- We kept baseline bot intact as a control.
- We made trade strategy opt-in rather than rewriting everything.
- We separated server facts (`World`), market facts (`Market`), and strategic phase logic (`TradeCommander`).
- We trusted `/update` cargo for own holdings, not only trade events.
- We used an event-driven market book rather than polling or guessing.
- We reused the proven intent executor for bot actions instead of hand-rolling trading-specific movement/mining.
- We designed strategy as phases because behavior before and after the first Rocket sale is fundamentally different.

Avoid saying:

- "The final strategy uses multiple factories to win."
- "The market fill is guaranteed instantly."
- "Tax directly removes energy." It reduces energy regeneration.
- "We know exact final performance from all logs" unless a graph confirms it.

## Testing / Metrics Context

Available evidence:

- Unit tests exist for `World`, pathing, strategy/commander decision logic, and intent machinery.
- Custom/pre-trade simulator and metric scripts were used to compare non-trading strategies.
- Logs exist under `exp/logs/` for baseline and trade experiments.
- Results/logs also exist under `results/v4/`.
- Economy graph assets exist under `results/economy_graphs/`.

Known presentation numbers:

- Baseline expected solo runtime: about 220 seconds.
- Trading strategy path: about 90 seconds.
- Market maker opens around 30 seconds.
- First-capital goal: roughly 990 Granite-equivalent.
- Rocket Part market seed price: 600K Granite.

Metric slide guidance:

- Use one clean visual if possible.
- Best chart options:
  - Bar chart: baseline ~220s vs trade path ~90s.
  - Timeline: start -> market open (~30s) -> first Rocket Part sale -> final buys -> final craft/win.
  - Phase breakdown if logs provide clean timestamps.
- Do not show raw logs on slides.
- Do not invent precise trial counts or confidence intervals.
- If using placeholders, label them as "representative" or "illustrative from our run logs."

## Security / Red-Team Context

The player-key quiz is meant as a light but serious red-team moment.

Safe framing:

- Server used plaintext HTTP.
- Player keys were observable on the network.
- We can show redacted/truncated key-like values and ask which are keys.
- Reveal: all are keys.
- Then immediately state the lesson: transport security matters, and red-team thinking includes infrastructure.

Do not:

- Display usable player keys.
- Name/blame teams.
- Make the slide feel like credential theft is the core achievement.

## Exploit / Bug Context: Negative Granite

There was also a negative Granite / 16-bit holding ceiling issue discovered during bigtrader testing.

Short version:

- Selling 1 Rocket Part should produce a windfall around 545K-600K Granite.
- Server holdings appear bounded by 16-bit quantity representation (`32767` max).
- In one run, post-sale cargo reported Granite as `32767`, while frontend/display behavior showed a negative-looking value around `-32k`.
- Practical lesson: the full theoretical windfall was not safely representable as normal cargo.
- Strategy implication: do not gate progress on `granite >= 100000`; instead detect that the Rocket Part sale landed and design around reachable/spendable Granite.
- Presentation framing: "Even the exploit had an exploit: the windfall overflowed the game economy representation."

Use this as an optional speaker-note detail under exploits/counters. Do not put too much protocol detail on a slide unless asked in Q&A.

## How To Use This In Slides

This file should inform accuracy and speaker notes. It should not become dense slide text.

Best use:

- Slide 2: game context.
- Slide 5/6: calculation and mispricing.
- Slide 9: one-factory final win.
- Slide 11: player-key red-team quiz.
- Slide 12: bot design architecture.
- Slide 13/14: experiments and metrics.

For PPTX generation, feed Claude:

1. `presentation_prep.md`
2. `claude_code_context.md`
3. `helpers.md`

Optional if Claude needs rule precision:

4. `docs/game.md`
5. `docs/map_config.md`
6. `docs/trade_config.md`

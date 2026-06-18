# Resurrection: MiningBots Challenge Presentation Prep

Audience: mixed non-technical judges + technical panel.  
Format: 20 min presentation + 10 min Q&A.  
Tone: academic and clear; trading/meme analogies explain the idea, not replace the technical story.

## Instructions For Claude / Slide Generator

Role: create a professional PPTX deck for an academic technical competition presentation. The audience includes senior non-technical judges and technical panel members. The deck should make the team look disciplined, strategic, and technically capable.

Output goal:

- Generate a complete PPTX-ready slide deck from this document.
- Use the slide flow below as the source of truth.
- Convert dense notes into visual slides, not text-heavy pages.
- Preserve all core facts, numbers, and strategy claims.
- Improve wording and titles where useful, but do not invent new results.

Style:

- Academic, polished, and confident.
- Clear enough for non-technical leaders; accurate enough for technical judges.
- Serious presentation with a few light jokes. Do not make it goofy.
- Trading analogies are explanatory aids, not the whole identity of the talk.
- Avoid startup-pitch buzzwords and generic consulting language.

Slide density:

- Each slide should have a strong title, one main visual, and at most 2-4 short pointer bullets.
- Prefer diagrams, equations, timelines, charts, and simple icon flows over paragraphs.
- Put detailed explanation in speaker notes, not on-slide text.
- One core idea per slide.
- If a slide has a calculation or graph, use fewer bullets.

Talk structure requirement:

- The overall structure of the talk must be visible by slide 1 or slide 2.
- Include a simple agenda/story map early:
  1. What game are we playing?
  2. Why direct mining hits a ceiling.
  3. Where market mispricing appears.
  4. How our bot exploits it.
  5. How we tested, red-teamed, and learned.

Questions to build into slide titles or speaker notes:

- What is the fastest path to one factory holding 20 Rocket Parts?
- Why is being a better miner not enough?
- What does the market price that the mining strategy misses?
- How do we turn one Rocket Part into enough capital for the full win?
- What can go wrong after the arbitrage is found?
- How did experiments change our design choices?

Non-negotiable facts:

- Win condition: one factory holds 20 Rocket Parts.
- Cargo across factories does not pool.
- Final strategy uses one factory for final Rocket Part holding/crafting path.
- Granite is the currency.
- Market maker starts around 30 seconds and refreshes every 10 seconds.
- Holding cap is base 200, +150 per non-factory bot.
- Holding tax reduces energy regeneration.
- One Rocket Part input estimate is roughly 990 Granite-equivalent.
- Rocket Part market seed price is roughly 600K Granite.
- Baseline expectation was roughly 220s; trade strategy path was roughly 90s.
- Player-key quiz must be redacted/truncated and framed as a security/red-team lesson. Do not show usable credentials.

Graph instructions:

- Use one main metric graph unless a second graph is clearly useful.
- Do not invent precise data beyond the numbers provided here.
- If raw data is not provided, create a clean placeholder chart with title, axes, and suggested series.
- Best graph choices: baseline ~220s versus trade ~90s, or a phase timeline showing market open, first Rocket Part sale, final buy, final craft.

Humor/meme guidance:

- Meme slides are light transitions and will be handled manually if needed.
- Keep quiz slide short: "Which of these are player keys?" reveal "All of them."
- Keep player-key content funny but professional: redacted, no usable credentials, clear security lesson.

Deliverable format inside PPTX:

- Slide title.
- Minimal on-slide bullets.
- Visual suggestion implemented where possible.
- Speaker notes for what to say.
- Keep slide text sparse enough to present live.

## Ideal Slide Flow

Target: 15 slides. ~75 seconds each, with 1-2 minutes buffer.

1. **Title: Mining The Market**
   - Simple opening pun: this looked like mining; our edge came from the market.
   - Team Resurrection, MiningBots Challenge.
   - Include tiny story map: Game -> Baseline -> Alpha -> Strategy -> Testing.

2. **Game Context: What Has To Happen**
   - Explain only required basics: bots, resources, crafting, market, energy, holding cap, win condition.
   - Include full talk structure if not shown on slide 1.
   - Meme option: "To confuse your enemies, you must confuse yourself" as transition into why the game looks simple but strategy is not.

3. **The Straight-Line Plan**
   - Normal answer: mine resources, craft intermediates, make Rocket Parts.
   - Our baseline optimized this path with lean fleet/pathing/task allocation.
   - Result: useful benchmark, but still around ~220s and bounded by mining physics.

4. **Where The Rules Created Opportunity**
   - Constraints: energy, async jobs, market opens at ~30s, holding tax, scarce spawns, path blocking.
   - Opportunities: market maker ladder, dense rare resources, direct intermediates.
   - Key lesson: once market exists, "best miner" may not be best strategy.

5. **Alpha: The Rocket Part Mispricing**
   - 1 Rocket Part inputs cost ~990 Granite-equivalent.
   - Rocket Part market seed price ~600K Granite.
   - First Rocket Part = capital raise, not progress bar.

6. **Calculation Slide: Why The Arbitrage Dominates**
   - Show component-cost estimate versus Rocket Part market price.
   - Use simple math: ~990 Granite-equivalent in, ~600K Granite out.
   - Point: this gap is too large for normal mining optimization to catch.

7. **Strategy Part 1: Raise First Capital**
   - Mine 990 Granite-equivalent by market open.
   - Prefer dense rare raws when market value per rarity/energy beats Granite.
   - Reposition factory early because factory energy is otherwise idle.

8. **Strategy Part 2: Rocket Part IPO**
   - Buy Steel, Composite, Circuit, Reactor Core.
   - Craft 1 Rocket Part.
   - Sell it into market.
   - Pun line: "Our first Rocket Part was not product; it was IPO."

9. **Strategy Part 3: Buy The Win In One Factory**
    - Use ~600K Granite to buy intermediates for 30 Rocket Parts.
    - Fill visible book, then place aggressive bids into market maker ladder.
    - Build non-factory bots for holding capacity.
    - Craft and hold final Rocket Parts in one factory, because cargo does not pool.

10. **Red Team: What Could Break Us**
    - Trades fail or fill too slowly.
    - Resource-scarce spawn delays first capital.
    - Holding tax cuts energy regeneration.
    - Path blocking and async job state cause bad actions.
    - Enemy/disruptor threat: reposition and scout perimeter.

11. **Quiz Time: Which Of These Are Player Keys?**
    - Show several key-looking values on screen.
    - Ask audience to guess which are real player keys.
    - Reveal: all of them.
    - Keep names blurred and keys redacted enough that no usable credential is exposed.
    - Point: red-team thinking includes the game infrastructure, not just bot strategy.

12. **How We Designed The Bot**
    - Start with minimal baseline mining bot.
    - Build pre-trade simulator to understand non-trading game economics.
    - Add metrics/logging to expose bottlenecks.
    - Keep baseline intact while experimenting with trade strategy.
    - Use live config/docs to avoid stale assumptions.
    - Move from "general miner" to phase-based strategy: capital mining, Rocket flip, Granite dump, final craft.

13. **Experiments: What We Tried**
    - Simulator and metric scripts tested fleet size, factory count, pathing, and task allocation.
    - Experiments killed weak ideas and supported the final bot design.
    - Keep this as process proof, not a data dump.

14. **Metric Graph: What Changed**
    - Show before/after: ~220s baseline vs ~90s live trade strategy.
    - Or show phase timeline: first capital, first RP sale, final buy, final craft.
    - Use one clear graph only.

15. **What We Took Away**
    - Strong strategy starts with understanding incentives.
    - Metrics beat vibes.
    - Good bot design means preserving a baseline while testing sharper ideas.
    - Red-team thinking improves both strategy and systems awareness.
    - Final claim: "We did not mine harder; we found what the game mispriced and built the bot to trade it."

## Slide 1: Mining The Market

Dense talking points:

- This looked like a mining race.
- We found the faster path in the market.
- Core idea: mine enough to create one Rocket Part, sell it, buy the rest.
- Team Resurrection built around that thesis, then tested where it broke.
- Show the whole talk arc in one line: Game -> Mining ceiling -> Market alpha -> Bot strategy -> Tests and takeaways.

Speaker notes:

> Our opening is deliberately simple: we mined the market. The game presents itself as a resource collection problem, but the winning path came from reading the economy. The talk follows that path: first the game, then the straight-line mining baseline, then the market mispricing, then the bot strategy, then how we tested and red-teamed it.

## Slide 2: Game Context

Dense talking points:

- You control autonomous bots on a hidden 100x100 grid.
- Bots mine resources, move, transfer cargo, build bots, craft items, and trade.
- Factory bots craft and trade.
- Miners collect raw resources.
- Scouts reveal map; all non-factory bots increase holding capacity.
- Resources convert through recipes into Rocket Parts.
- Granite acts like cash.
- Market lets factories buy/sell non-Granite resources.
- Energy is spent on actions; bad actions waste tempo.
- Jobs are asynchronous: action accepted now, result arrives later.
- Win target: one factory holds 20 Rocket Parts as fast as possible.
- Structure reminder: understand rules, find bottleneck, exploit market, validate with experiments.

Speaker notes:

> The minimum context is this: bots gather resources, factories convert resources into higher-level items, and the market lets us buy or sell resources. Granite is the cash unit. The final target is Rocket Parts. Because actions take time and consume energy, the game rewards good sequencing, not just good recipes.

Meme placement:

> Put "To confuse your enemies, you must confuse yourself" here as a joke about first reading the rules. Then immediately explain that our job was to remove that confusion into a clean strategy.

## Slide 3: The Straight-Line Plan

Dense talking points:

- The obvious strategy is to mine raw resources, craft intermediates, then craft Rocket Parts.
- We built this seriously first, not as a strawman.
- Baseline stayed lean: starting miners plus 1 advanced miner for Silicon.
- We optimized pathing and task allocation to start constrained resources quickly.
- Expected solo runtime: ~220s.
- Takeaway: good mining still had a hard ceiling.

Speaker notes:

> This slide motivates the rest. Our baseline was not bad; it was the disciplined straight-line solution. It gave us a benchmark and taught us where time was really going. The important discovery was that even optimized mining was still bounded by movement, energy, cargo, and crafting time.

## Slide 4: Where The Rules Created Opportunity

Dense talking points:

- Main practical constraint: energy.
- Hidden map gets resolved quickly enough.
- Async jobs are manageable if state tracking is correct.
- Market/tax can be managed, but timing matters.
- Adversary impact is limited, but not ignored.
- Market maker starts around 30 seconds and refreshes every 10 seconds.
- Holding cap: base 200, +150 per non-factory bot.
- Holding tax: every 20% over cap reduces energy regen by 20.
- Factories do not increase holding cap.
- Final cargo does not pool across factories; the win needs one factory holding all 20 Rocket Parts.

Speaker notes:

> This is where the game stopped being just a mining problem. Energy and async jobs define execution discipline, but the market creates a different path. Once we saw market maker timing, holding cap, and the fact that one factory must hold the final parts, we could design around the actual incentives.

## Slide 5: Alpha

Dense talking points:

- One Rocket Part input cost estimate: ~990 Granite-equivalent.
- Rocket Part market seed price: ~600K Granite.
- Price gap is massive enough to dominate all smaller optimizations.
- First Rocket Part becomes seed capital.
- We buy direct intermediates for 30 Rocket Parts for redundancy.
- Live result target/observed: ~90s path versus ~220s baseline expectation.

Speaker notes:

> This was the moment the strategy changed. A Rocket Part is built from components, but its market price was disconnected from component cost. That is the same intuition as ETF arbitrage: if the basket is cheap and the instrument is expensive, create the instrument and sell it.

## Slide 6: Calculation Slide

Dense talking points:

- Show the arbitrage as a simple equation.
- Approximate input cost for 1 Rocket Part: ~990 Granite-equivalent.
- Rocket Part market seed price: ~600K Granite.
- Spread is hundreds of times larger than the input cost.
- Therefore the best "mining" improvement is to stop mining after enough capital and trade.

Suggested visual:

```text
~990 Granite-equivalent
  -> buy/craft 1 Rocket Part
  -> sell around 600K Granite
  -> buy final Rocket Part inputs
```

Speaker notes:

> This slide should be the cleanest proof of the strategy. The numbers are intentionally simple. If one Rocket Part costs roughly one thousand Granite-equivalent to assemble and sells around six hundred thousand, then the first Rocket Part is not an item, it is leverage.

## Slide 7: Strategy 1 - Raise Capital

Dense talking points:

- Goal: reach ~990 Granite-equivalent before market open.
- Mine Granite or better: rare raw resources can be denser stores of value.
- Vibranium and other scarce raws can beat Granite because market value per rarity/effort is high.
- Silicon is gated by advanced miners, so we prefer trading for Silicon-linked intermediates.
- Factory repositions early to support capital mining because factory energy is otherwise underused.

Speaker notes:

> We are not mining every resource equally. We score resources by how quickly they convert into useful purchasing power. Dense rare resources are like carrying higher denomination bills: same cargo/time budget, more market value.

Optional detail if asked:

- We scored resources by how quickly they became useful purchasing power, not by raw quantity mined.

## Slide 8: Strategy 2 - Rocket Part IPO

Dense talking points:

- Buy direct intermediates: Steel, Composite, Circuit, Reactor Core.
- Craft the first Rocket Part.
- Sell it around the 600K Granite market price.
- This is the transition from mining economy to market economy.
- Pun: first Rocket Part = IPO / liquidity event.

Speaker notes:

> The first Rocket Part is not treated as 5% progress toward the target. It is treated as a liquidity event. After it sells, the bot stops being capital constrained and becomes execution constrained.

## Slide 9: Strategy 3 - Buy The Win In One Factory

Dense talking points:

- Use sale proceeds to buy direct intermediates for 20+ Rocket Parts.
- We target 30 Rocket Parts worth of inputs to absorb misses and redundancy.
- Fill visible book first.
- Then post aggressive bids so the market maker ladder fills us.
- Build 1-2 miners before trade.
- Later build 2 scouts and 1 more miner.
- Craft final Rocket Parts in one factory, because cargo across factories does not pool.
- Reposition to farthest/safest corner before mega trade.

Speaker notes:

> This is where many strategies die: getting rich is not the same as winning. The bot has to convert Granite into exactly the right materials quickly, avoid holding-tax damage, and craft inside the one factory that can satisfy the win condition.

## Slide 10: Red Team

Dense talking points:

- Trade failure: fallback to mining/crafting mode.
- Slow fills: became a serious bottleneck.
- Resource-scarce spawn: can delay first trade by decisive seconds.
- Holding tax: mitigated with non-factory capacity bots and dumping excess Granite.
- Path blocking: caused early failures, then improved.
- Enemy disruption: low observed impact, but planned for with scouts and relocation.
- Disruptor-specific testing was limited, but the strategy still reduced exposure with scouting and repositioning.

Speaker notes:

> Red-teaming meant asking how our own strategy fails. The arbitrage is huge, but execution still matters. Most failure modes came from timing: getting first capital too late, fills arriving too slowly, or cargo/tax interactions draining energy.

Keep this slide high-level unless there is a clean failure screenshot.

## Slide 11: Quiz Time

Dense talking points:

- Ask: "Which of these are player keys?"
- Show 4-6 key-looking strings.
- Reveal: all are player keys.
- Keep team names blurred.
- Keep keys redacted/truncated so none are usable credentials.
- Point is funny, but also serious: plaintext HTTP made secrets observable.
- Tie back to red-team mindset: real systems have surfaces outside core algorithm.

Speaker notes:

> This is the fun red-team slide. We ask which values are real player keys, then reveal that all are. Keep it redacted. The point is not to leak credentials; the point is that system design choices matter. The game used plaintext HTTP, so player keys were observable on the network. That is exactly the kind of thing a red-team mindset catches.

Visual:

- Redacted/blurred screenshot with key-like values.
- Big reveal: "All of them."

## Slide 12: How We Designed The Bot

Dense talking points:

- Began with a normal mining/crafting bot.
- Built a pre-trade simulator to understand the non-trading economy.
- Added metric printing and scripts to identify bottlenecks.
- Used simulator questions to guide implementation:
  - Are extra factories worth it, or does one factory win faster?
  - Is early capacity better than early speed?
  - Which phase dominates runtime?
- Preserved baseline bot as comparison.
- Added trade strategy as opt-in path.
- Used live config/docs so recipes, prices, and tax were not hardcoded.
- Designed the bot as phases:
  - capital mining
  - first Rocket Part flip
  - Granite dump
  - final crafting

Speaker notes:

> This slide is about design discipline. We did not jump straight into the final trading bot. We first built enough baseline and simulation infrastructure to understand the game. Then we kept the baseline as a control, added metrics, and used phase-based design so the bot could behave differently before and after the market opportunity.

Keep code names out unless panel asks; this slide is about design process.

## Slide 13: Experiments

Dense talking points:

- Pre-trade simulator compared normal mining strategies cheaply.
- Metric scripts exposed phase timings and bottlenecks.
- Experiments we cared about:
  - lean fleet versus more miners
  - one factory versus extra factories
  - early capacity versus early speed
  - pathing/task allocation changes
- Message: we used experiments to kill weak ideas early.

Speaker notes:

> After the design slide, this proves the process. We did not rely on intuition alone. We simulated, measured, compared, kept the parts that improved runtime, and discarded ideas that looked attractive but did not pay back.

## Slide 14: Metric Graph

Dense talking points:

- Use this one slide to show final improvement.
- Candidate graphs:
  - 220s baseline expectation vs 90s live trade path.
  - Timeline: 0s start, 30s market open, first RP sale, final buy, final craft.
  - One clean experiment/result chart if better than before/after.
- Message: strategy was tested live and improved from observed bottlenecks.

Speaker notes:

> This graph should make the final result tangible. The audience should see that the arbitrage did not remain a whiteboard idea: it turned into a faster execution path with measured phases and known failure modes.

- Prefer one readable chart over multiple noisy ones.

## Slide 15: What We Took Away

Dense talking points:

- Best strategies come from understanding incentives, not optimizing blindly.
- Baseline first made the trading strategy credible.
- Simulator + metrics kept debate grounded.
- Trading alpha was only useful because execution was disciplined.
- Red-team thinking helped us see both game mechanics and infrastructure risks.
- What leaders should remember:
  - strategic discipline
  - production design
  - testing and metrics
  - adaptation under new conditions
  - sharp but responsible red-team instincts

Speaker notes:

> The takeaway is not just that we found an arbitrage. The takeaway is how we worked: understand the system, build a baseline, measure bottlenecks, test alternatives, keep what works, and stay alert to adversarial details. The strategy was exciting because the process made it executable.

Closing claim options:

- "We did not mine harder; we found what the game mispriced and built the bot to trade it."
- "Resurrection mined enough to mint one Rocket Part, then used the market to resurrect the rest."
- "We turned pickaxes into purchasing power."

## Remaining Choices

- Pick one or two clean graphs: experiments if useful, trade strategy results if only one graph survives.
- Add team-member names only where each person is comfortable owning the point.
- Pick one closing line from the options above.

# Resurrection: MiningBots Challenge Presentation Prep

Audience: mixed non-technical judges + technical panel.  
Format: 20 min presentation + 10 min Q&A.  
Tone: professional, chill, and clear; trading/meme analogies explain the idea, not replace the technical story.

## Instructions For Claude / Slide Generator

Role: create a professional PPTX deck for an academic technical competition presentation. The audience includes senior non-technical judges and technical panel members. The deck should make the team look disciplined, strategic, and technically capable.

Output goal:

- Generate a complete PPTX-ready slide deck from this document.
- Use the slide flow below as the source of truth.
- Convert dense notes into visual slides, not text-heavy pages.
- Preserve all core facts, numbers, and strategy claims.
- Improve wording and titles where useful, but do not invent new results.

Style:

- Professional, polished, and relaxed.
- Light background, simple template, strong contrast.
- Clean academic/technical look, not corporate-dark or startup-neon.
- Use a restrained palette: dark text, light canvas, one strong accent color, one secondary accent.
- Clear enough for non-technical leaders; accurate enough for technical judges.
- Serious presentation with a few light jokes. Do not make it goofy.
- Trading analogies are explanatory aids, not the whole identity of the talk.
- Avoid startup-pitch buzzwords and generic consulting language.

Slide density:

- Each slide should have a strong title, one main visual, and at most 2-4 short pointer bullets.
- Prefer diagrams, equations, timelines, charts, and simple icon flows over paragraphs.
- Use simple but strong visuals: large equation, phase pipeline, timeline, bar chart, or one clean screenshot.
- Avoid decorative clutter, dense tables, tiny labels, and full paragraphs.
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
   - We used it as the benchmark.
   - It was bounded by mining physics.

4. **Where The Rules Created Opportunity**
   - Key constraints: energy, one-job-at-a-time bots, holding cap, one-factory win.
   - Key opportunity: market opens at ~30s.
   - Once market exists, "best miner" may not be best strategy.

5. **Alpha: Rocket Part ETF**
   - Funny/meme transition slide.
   - Title idea: "We discovered the Rocket Part ETF was mispriced."
   - Minimal text: "Basket cheap. ETF expensive."

6. **Calculation Slide: Why The Arbitrage Dominates**
   - Show component-cost estimate versus Rocket Part market price.
   - Use simple math: ~990 Granite-equivalent in, ~600K Granite out.
   - Point: this gap is too large for normal mining optimization to catch.

7. **Phase 1: Set Up And Raise Capital**
   - Mine toward ~990 Granite-equivalent.
   - Add 1-2 mining bots if resources allow.
   - Reposition factory closer to useful raw clusters.

8. **Phase 2: Get Ready For The Trade**
   - Move factory toward a far/safe corner.
   - Prepare first Rocket Part input purchase/craft.
   - Set up scouts/disruptors to reduce steal/disruption risk.

9. **Phase 3: Execute The Trade**
    - Craft/sell first Rocket Part for ~600K Granite.
    - Sweep asks and post aggressive bids for final intermediates.
    - Craft and hold final Rocket Parts in one factory, because cargo does not pool.

10. **Exploits And Counters**
    - Three visual tiles only:
      - Stopwatch/race: "Can someone trade before us?"
      - Radar/shield: "Can someone steal or disrupt endgame?"
      - Order book/filter: "Can someone fill our big bid cheaply?"

11. **When It Comes To Exploits... Quiz Time**
    - Title asks: "Which of these are player keys?"
    - Show only key-looking values.
    - Reveal: all of them.

12. **How We Designed The Bot**
    - Four simple visual tiles:
      - Calculator: meta-analysis + economic simulator.
      - Gauge/chart: metric printing.
      - Branches: parallel exploration + shared learnings.
      - Live document: docs refreshed from live configs.
      - Lab sliders: experiments to tune parameters.

13. **Experiments: What We Tried**
    - Short experiment cards.
    - Card 1: blackboard/guild architecture; flexible but too slow for short games.
    - Card 2: fleet/build-parameter sweeps; measured before adopting.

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

- This looked like mining; the winning edge was market structure.
- Team Resurrection built around that thesis, then tested where it broke.
- Show the whole talk arc in one line: Game -> Mining ceiling -> Market alpha -> Bot strategy -> Tests and takeaways.

Speaker notes:

> Our opening is deliberately simple: we mined the market. The game presents itself as a resource collection problem, but the winning path came from reading the economy. The talk follows that path: first the game, then the straight-line mining baseline, then the market mispricing, then the bot strategy, then how we tested and red-teamed it.

## Slide 2: Game Context

Dense talking points:

- You control autonomous bots on a hidden 100x100 grid.
- Miners collect resources; factories craft, build, and trade.
- Granite acts like cash; the market trades non-Granite resources.
- Energy and async jobs make sequencing matter.
- Win target: one factory holds 20 Rocket Parts.

Speaker notes:

> The minimum context is this: bots gather resources, factories convert resources into higher-level items, and the market lets us buy or sell resources. Granite is the cash unit. The final target is one factory holding 20 Rocket Parts. Because actions take time and consume energy, the game rewards sequencing, not just recipes.

Meme placement:

> Put "To confuse your enemies, you must confuse yourself" here as a joke about first reading the rules. Then immediately explain that our job was to remove that confusion into a clean strategy.

## Slide 3: The Straight-Line Plan

Dense talking points:

- The obvious strategy is to mine raw resources, craft intermediates, then craft Rocket Parts.
- We built a serious lean baseline to understand normal play.
- Expected solo runtime was about ~220s.
- Takeaway: even good mining was bounded by movement, energy, cargo, and crafting time.

Speaker notes:

> This slide motivates the rest. Our baseline was not bad; it was the disciplined straight-line solution. It gave us a benchmark and taught us where time was really going. The important discovery was that even optimized mining was still bounded by movement, energy, cargo, and crafting time.

## Slide 4: Where The Rules Created Opportunity

Dense talking points:

- Energy is the main practical constraint.
- Bots can only run one job at a time.
- Market maker starts around 30 seconds and refreshes every 10 seconds.
- Holding cap: base 200, +150 per non-factory bot.
- Final cargo does not pool across factories; the win needs one factory holding all 20 Rocket Parts.

Speaker notes:

> This is where the game stopped being just a mining problem. Energy and job rules define execution discipline, but the market creates a different path. Once we saw market maker timing, holding cap, and the one-factory win condition, we could design around the actual incentives.

## Slide 5: Alpha - Rocket Part ETF

Dense talking points:

- Meme / transition slide.
- Title option: "The Rocket Part ETF Was Mispriced."
- One-line subtitle: "Basket cheap. ETF expensive."
- Let slide 6 carry the math.

Speaker notes:

> This is the reveal. A Rocket Part is built from a basket of components, but the market priced the final item far above the basket. That is the ETF arbitrage analogy: if the basket is cheap and the instrument is expensive, create the instrument and sell it. The next slide shows the numbers.

## Slide 6: Calculation Slide

Dense talking points:

- Show the arbitrage as a simple flow of thought, not a spreadsheet.
- Different raws feed into a "Granite-equivalent capital" cell.
- Dense raws matter because their market value per mining effort beats plain Granite.
- First Rocket Part input basket:
  - market input basket: about 900 Granite at seed prices
  - operational target/safety number: about 990 Granite
  - helper fair value: about 699 Granite-equivalent by energy model
- Rocket Part market seed price: about 600K Granite.
- Sale proceeds can buy the full final kit many times over; after this, execution risk dominates capital cost.

Suggested visual:

```text
Granite / Vibranium / Adamantite / Unobtanium / Silicon
       adjusted fair value vs market value
                    |
                    v
        ~990 Granite-equivalent capital
                    |
                    v
  1 Rocket Part input basket
  (~900 market, ~990 target, ~699 fair)
                    |
                    v
           1 Rocket Part
                    |
                    v
             ~600K Granite
                    |
                    v
  final kit inputs for 20+ Rocket Parts
  (40-RP buffer cost is tiny versus 600K;
   MM/execution can consume much more due ladder/dump pricing)
```

Speaker notes:

> This slide should be the cleanest proof of the strategy. The numbers are intentionally simple. The direct input basket is roughly a thousand Granite operationally, while the Rocket Part market price is around six hundred thousand. The exact fair-price model lives in helpers.md; the presentation point is that the first Rocket Part is not an item, it is leverage. For the final kit, separate theoretical input value from execution cost: the market maker ladder and our dump strategy can spend far more than the theoretical basket cost, but the sale proceeds are so large that capital is no longer the bottleneck.

## Slide 7: Phase 1 - Set Up And Raise Capital

Dense talking points:

- Target: reach ~990 Granite-equivalent by market open.
- Mine dense raws, not just Granite.
- Build 1-2 extra mining bots if resources allow.
- Reposition factory closer to high-value raw clusters.

Suggested visual:

```text
known nearby raws
   -> score by Granite-equivalent per effort
   -> mine/deliver + add miners if cheap
   -> factory shifts closer
   -> ~990 GE
   -> market opens
```

Speaker notes:

> The first phase is capital formation. We are not mining every resource equally; we are mining whatever becomes useful purchasing power fastest. If we can cheaply add miners, we do; if factory movement saves delivery time, we use it. The goal is to hit the first trade threshold quickly.

Speaker backup:

- We scored resources by how quickly they became useful purchasing power, not by raw quantity mined.

## Slide 8: Phase 2 - Get Ready For The Trade

Dense talking points:

- Move factory toward a far/safe corner before the big trade.
- Prepare the one-Rocket-Part input purchase and craft path.
- Place scouts/disruptors around the factory to reduce steal/disruption risk.

Suggested visual:

```text
~990 GE ready
  -> factory moves to safer corner
  -> scouts/disruptors form perimeter
  -> first Rocket Part inputs ready
```

Speaker notes:

> The second phase is preparation. The trade creates a short window where we become valuable and vulnerable, so we do not only prepare inputs; we prepare position. The factory moves away from obvious conflict, and scouts/disruptors reduce the risk of someone interfering at the worst moment.

## Slide 9: Phase 3 - Execute The Trade

Dense talking points:

- Craft and sell the first Rocket Part around the 600K Granite market price.
- Use proceeds to buy final intermediates: clear asks, then post aggressive bids.
- Craft and hold final Rocket Parts in one factory; cargo does not pool.

Suggested visual:

```text
1 Rocket Part
  -> sell around ~600K Granite
  -> sweep asks + maker bids
  -> final input kit (+ buffer)
  -> one factory crafts/holds 20 Rocket Parts
```

Speaker notes:

> This is where many strategies die: getting rich is not the same as winning. The bot has to convert Granite into exactly the right materials quickly, avoid holding-tax damage, and craft inside the one factory that can satisfy the win condition.

## Slide 10: Exploits And Counters

Dense talking points:

- Use 3 tiles. Each tile gets one icon/visual and one line.
- Stopwatch/race visual: "Can someone trade before us?"
- Radar/shield visual: "Can someone steal or disrupt endgame?"
- Order book/filter visual: "Can someone fill our big bid cheaply?"
- Speaker note: negative Granite / int16 cap bug showed the server could not represent the full windfall cleanly.

Speaker notes:

> Presenter explains the counters verbally. For the race: phase 1 is optimized close to theoretical maximum and dense-raw mining helps even with bad spawns. For endgame defense: scouts scan around the factory and disruptors threaten chain reactions. For market defense: we sweep visible asks before posting the high bid so others cannot cheaply fill against us.
> Also mention if useful: the Rocket Part sale exposed a negative Granite / 16-bit holding ceiling bug. The lesson was to design around reachable, spendable Granite and not assume the UI/displayed windfall was real.

## Slide 11: When It Comes To Exploits... Quiz Time

Dense talking points:

- Slide title: "When it comes to exploits... quiz time: which of these are player keys?"
- On-slide content: only the key-looking values.
- Reveal text: "All of them."

Speaker notes:

> Keep this slide minimal. We show key-looking values, ask which are player keys, then reveal all of them are. The joke is that the server used plaintext HTTP, so packet sniffing exposed them. Keep actual values redacted/truncated enough that no usable credentials are shown.

Visual:

- Title + key list only.
- Then reveal: "All of them."

## Slide 12: How We Designed The Bot

Dense talking points:

- Use simple tiles/icons, not dense bullets.
- Calculator visual: meta-analysis + economic simulator.
- Gauge/chart visual: metric printing.
- Branches visual: parallel strategy exploration + shared learnings.
- Live document visual: docs updated regularly from live configs.
- Lab sliders visual: extensive experiments to tune parameters.

Speaker notes:

> This slide is about how we worked. We used meta-analysis and an economic simulator to understand the search space, printed metrics to make bottlenecks visible, explored options in parallel, merged learnings through shared docs, kept configs current from live data, and ran experiments to choose parameters.

Keep code names out unless panel asks; this slide is about design process.

## Slide 13: Experiments

Dense talking points:

- Use 2-3 compact experiment cards.
- Experiment 1: blackboard/guild architecture.
  - Idea: bots submit tasks to a shared blackboard; bots or bot-guilds independently pick tasks and finish them.
  - Pro: general architecture, adaptable to many game formats.
  - Con: too much coordination overhead for very short games; benefits do not kick in.
  - Decision: use more direct phase-based control for final strategy.
- Experiment 2: fleet/build-parameter sweeps.
  - Idea: vary miners, scouts, and factory assumptions.
  - Pro: fast way to find bottlenecks.
  - Con: some improvements did not pay back inside a short game.
  - Decision: keep only changes that improved speed to trade/win.
- Message: experiments were not failures; they narrowed the search space.

Speaker notes:

> This slide should show judgment. The blackboard architecture is a good example: it is elegant and general, but in a 90-second game, coordination overhead matters more than long-term flexibility. We kept the lesson and moved toward direct phase control.

## Slide 14: Metrics: What Changed

Dense talking points:

- Use a 2x2 layout: two pairs of plots.
- Pair 1: baseline / pre-trade comparison.
  - Plot A: baseline rocket pace or phase timeline.
  - Plot B: improved/miner/fleet experiment.
  - Caption includes median time for both.
- Pair 2: trading-enabled comparison.
  - Plot C: trade phase timeline.
  - Plot D: final Rocket Part / win-time curve.
  - Caption includes median time for both.
- Keep plot labels large; put only median times and one takeaway on slide.

Speaker notes:

> This slide is the evidence slide. We show two pairs: first, the baseline experiments that motivated the search for a better strategy; second, the trading-enabled runs that show the improvement. The presenter should call out median times for each pair rather than explaining every curve.

Slide text:

```text
Annotate each plot with its median time.
Takeaway: experiments moved us from mining optimization to market execution.
```

## Slide 15: What We Took Away

Dense talking points:

- Use a 2x2 "what we learned" grid with one icon and one sentence each.
- Learning 1: Incentives beat surface mechanics.
  - The game looked like mining; the edge was pricing.
- Learning 2: A baseline makes bold strategy credible.
  - We earned the right to pivot by first understanding normal play.
- Learning 3: Metrics turn arguments into decisions.
  - Simulations, logs, and medians replaced taste debates.
- Learning 4: Exploits still need engineering discipline.
  - The alpha only mattered because state, timing, tax, and adversaries were handled.

Suggested visual:

```text
┌────────────────────────────┬────────────────────────────┐
│ Incentives > surface rules │ Baseline before moonshot    │
│ "pricing, not pickaxes"    │ "know normal before weird"  │
├────────────────────────────┼────────────────────────────┤
│ Metrics > opinions         │ Exploit + discipline        │
│ "logs settled debates"     │ "edge must survive reality" │
└────────────────────────────┴────────────────────────────┘

Footer: We did not mine harder; we found what the game mispriced.
```

Speaker notes:

> The closing should make us look like a team that can reason under uncertainty. The arbitrage is the memorable part, but the process is the transferable part: understand incentives, build the baseline, measure decisions, then engineer the exploit so it survives the messy real game.

Closing line:

- "We did not mine harder; we found what the game mispriced."

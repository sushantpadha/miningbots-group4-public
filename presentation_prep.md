# Resurrection: MiningBots Challenge Presentation Prep

Audience: mixed technical and non-technical judges.  
Format: 20 minute presentation + 10 minute Q&A.  
Tone: academic, clear, serious. Trading analogies are explanation tools, not literal claims.

Suggested deck: 12 slides. Rough pacing: 90 seconds per slide, with 2 minutes buffer.

## Slide 1: Opening Claim

**Title:** We Turned A Mining Race Into A Market Strategy

Dense talking points:

- Team Resurrection approached MiningBots as optimization under uncertainty.
- Goal: acquire 20 Rocket Parts as fast as possible.
- Key insight: fastest path was not "mine everything"; fastest path was to exploit market structure.
- We found a massive Rocket Part arbitrage: build one, sell it, use proceeds to buy enough intermediates for the win.
- Final strategy combines economic reasoning, production-grade bot control, and iterative testing.

Speaker notes:

> Our core claim is simple: the game looks like a mining game, but the winning strategy emerged from reading it as a market. Once we understood the rules, the objective became capital conversion: mine just enough to create the first Rocket Part, sell it at a huge premium, then use that capital to buy the rest of the win condition.

## Slide 2: The Mandate

**Question:** What did we understand the challenge to be?

Dense talking points:

- Objective: win fastest by reaching the Rocket Part quota.
- Win condition: 20 Rocket Parts crafted or bought, concentrated into the winning factory state.
- Game ends when a player hits the condition; 2nd/3rd positions depend on Rocket Part counts.
- Bot must act autonomously: join, observe, mine, trade, craft, build, reposition, recover from failures.
- Main constraint in practice: energy.
- Other constraints: hidden map, async jobs, market timing, holding tax, resource scarcity, adversaries.
- Strategic question: is robust-but-slower better than fast-and-opportunistic? We chose fast, with fallbacks.

Speaker notes:

> We framed the problem as a real-time autonomous strategy problem. The bot does not get to pause and ask for help. It has to observe partial state, make decisions under time pressure, and convert actions into Rocket Parts faster than opponents. The hidden map and async jobs mattered, but energy was the constraint that kept showing up: every bad movement, bad mining target, or delayed trade converted directly into lost tempo.

## Slide 3: Baseline Before The Breakthrough

**Question:** What was the default strategy before trading alpha?

Dense talking points:

- Baseline: lean mining fleet.
- Add only 1 advanced miner for Silicon.
- Optimize pathfinding and task allocation.
- Start Silicon mining quickly.
- Build Rocket Part supply chain as efficiently as possible.
- Solo expected runtime: about 220 seconds.
- Useful baseline, but still bounded by mining/crafting physics.

Speaker notes:

> Before the arbitrage strategy, we were solving the game in the obvious but disciplined way: optimize mining, reduce wasted movement, assign bots better, and start the constrained resources early. This taught us the bottlenecks. It also showed us the ceiling: even a good miner is still limited by travel, energy, cargo, and recipe chain depth.

## Slide 4: The Game As A Market

**Question:** What are mechanics and incentives?

Dense talking points:

- Granite = cash.
- Raw resources = inventory.
- Intermediates = production inputs.
- Rocket Part = ETF-like basket of components.
- Market maker provides laddered liquidity after market opens.
- Resting bids can fill if above market maker ask ladder.
- Holding cap: base 200, +150 per non-factory bot.
- Tax: every 20% over cap costs 20 energy, max over-cap percentage 400%.
- Factories do not increase holding cap.

Speaker notes:

> We used the ETF analogy because it explains the gap cleanly. A Rocket Part is made from a basket: Steel, Composite, Circuit, and Reactor Core. If the basket is cheap and the Rocket Part sells for a huge price, the rational move is not to keep mining. It is to create the expensive instrument from cheap parts and sell it.

## Slide 5: Our Alpha

**Question:** What did we discover that gave us an edge?

Dense talking points:

- One Rocket Part fair component cost: roughly 990 Granite-equivalent.
- Best ask / market price: about 600K Granite.
- This is not subtle optimization; this is structural mispricing.
- First Rocket Part is not "1 of 20"; it is seed capital.
- After sale, use Granite to buy intermediates for 20+ Rocket Parts.
- We target 30 Rocket Parts worth of intermediates for redundancy.
- Live strategy reached about 90 seconds versus 220 seconds baseline expectation.

Speaker notes:

> The important mental shift was that the first Rocket Part was not product. It was financing. We were effectively doing creation-redemption: buy the underlying basket, create the Rocket Part, sell it at a massive premium, then use the proceeds to buy the win. The spread was so large that the strategy stopped being a marginal improvement and became the central thesis.

Catchy phrasing options:

- "The first Rocket Part was our IPO."
- "We mined just enough to buy the game."
- "Baseline mined the mountain; we bought the helicopter."
- "This was not pickaxe optimization. This was balance-sheet strategy."

## Slide 6: Massive Arbitrage Strategy

**Question:** What exactly happens?

Dense talking points:

1. Mine roughly 990 Granite-equivalent by the 30 second market open.
2. Prefer dense rare raws when they convert better than Granite.
3. Sell mined raws / use Granite to buy first Rocket Part intermediates.
4. Craft 1 Rocket Part.
5. Sell Rocket Part into market for around 600K Granite.
6. Buy direct intermediates for final Rocket Parts.
7. Build enough capacity to survive holding tax and craft fast.
8. Craft in parallel and finish.

Speaker notes:

> The strategy is simple to explain but hard to execute. The bot has to get to 990 Granite-equivalent quickly, time the market opening, buy the right intermediates, craft, sell, and then immediately convert the large Granite balance into useful inventory before tax and timing risk eat the edge.

## Slide 7: Exploits, Not Shortcuts

**Question:** What can be exploited, and what makes it hard?

Dense talking points:

- Exploit 1: Rocket Part market price disconnected from component value.
- Exploit 2: rare resources act as dense Granite storage.
- Exploit 3: market maker ladder can fill large orders if we post aggressively.
- Exploit 4: direct intermediate buys skip slow raw mining and recipe chain.
- Exploit 5: parallel factories reduce final crafting bottleneck.

Hard parts:

- Market fill speed became limiting.
- Trades can fail.
- Resource-scarce spawn can cost decisive seconds.
- Holding tax punishes large balances and escrow.
- Final materials must end in winning factory path.
- Enemy/disruptor risk is low but not zero.
- Path blocking caused early failures. **TODO: add one concrete example/log.**

Speaker notes:

> We were not exploiting a bug. We were exploiting incentives. The market assigned a huge value to Rocket Parts relative to their inputs. Our job was to turn that into a reliable action sequence. Most of the engineering work was around making the opportunity executable: order timing, pathing, energy, capacity, and fallback behavior.

## Slide 8: Secret Sauce

**Question:** How does the algorithm actually work?

Dense talking points:

- Phase 1: optimized capital mining.
  - Mine rare, dense resources when value-per-energy beats Granite.
  - Reposition factory because factory energy is otherwise underused early.
  - Accumulate 990 Granite-equivalent in under 30 seconds in most games.
- Phase 2: first Rocket Part flip.
  - Buy Steel, Composite, Circuit, Reactor Core.
  - Craft 1 Rocket Part.
  - Sell into high market price.
- Phase 3: Granite dump.
  - Fill visible book.
  - Place highest bids to let market maker ladder fill us.
  - Buy intermediates for 30 Rocket Parts plus bot parts.
- Phase 4: final execution.
  - Build 1-2 miners before trade.
  - Later build 2 scouts and 1 more miner.
  - Use 2 factories for final crafting.
  - Reposition toward farthest/safest corner before mega trade.

Speaker notes:

> The most important engineering idea is phased behavior. The bot is not one generic miner. It changes personality as the game changes: first it is a capital miner, then a trader, then a capacity manager, then a factory scheduler. That is why the strategy works in real time rather than only on paper.

TODOs:

- **TODO: exact resource scoring formula.**
- **TODO: exact implemented final build counts if different from above.**
- **TODO: exact phrase for "2 factories" final material consolidation.**

## Slide 9: Implementation Architecture

**Question:** How did we implement this in a large codebase?

Dense talking points:

- Language: C++.
- Kept baseline bot intact.
- Trade strategy is separate / opt-in.
- Live `/update` websocket drives authoritative bot/cargo/job state.
- `/trades` websocket drives market book.
- Market book tracks exact order state.
- World model tracks holdings, positions, known resources, terrain, blocked cells, quota.
- Strategy loop issues one action per eligible bot and respects async job lifecycle.
- Tests and scripts made switching between test and deploy runs easy.

Speaker notes:

> We treated this as production strategy code, not a one-off script. The baseline bot stayed available, the trading strategy was isolated, and the state model made the server authoritative. That mattered because market fills are not real until they appear in actual bot cargo updates.

TODOs:

- **TODO: exact module/class names to mention from final code.**
- **TODO: what Siddharth implemented.**
- **TODO: what Akshat implemented.**
- **TODO: what trade behavior is fully implemented versus planned.**

## Slide 10: Build, Test, Iterate

**Question:** How did we build and improve it?

Dense talking points:

- Principle: fail fast, let data decide.
- Wrote high-level simulator for non-trading game.
- Used metric printing + analysis scripts to extract insights.
- Tested questions like: are 3 factories worth it, or is 2 better EV?
- Explored different architectures in parallel.
- Carried forward strengths, abandoned weaker versions.
- Maintained comprehensive docs from live config/API state.
- Used branches to avoid blocking each other.
- Unit tests covered expected behavior.
- Custom server helped test behaviors early.
- Repeated live tests surfaced failure modes and edge cases.

Speaker notes:

> The team process was important. We did not argue abstractly about whether three factories "felt" better. We simulated, tested, and inspected logs. When an idea failed, we kept the learning and threw away the code. That let us move quickly without accumulating too much dead architecture.

## Slide 11: How We Worked

**Question:** How did we work as a team?

Dense talking points:

- Team model: research desk + engineering desk.
- Sushant:
  - Meta-analysis.
  - High-level economic simulator for non-trading game.
  - Metric printing and analysis scripts.
  - Presentation material collation.
- Siddharth:
  - **TODO.**
- Akshat:
  - **TODO.**
- Shared docs kept game API understanding synchronized.
- Separate branches enabled parallel exploration.
- Disagreement example:
  - Build miners/scouts early versus optimize starting miners.
  - Tested both; settled on later/minimal early build approach.
- Decision principle: data over preference.

Speaker notes:

> Our collaboration pattern was to convert disagreements into experiments. The early fleet debate is a good example: one view was to build more capacity early, another was to avoid delaying the trade. We tried both and selected the version that got us to the market opportunity faster.

## Slide 12: Risk, Ethics, And Final Verdict

**Question:** Would we deploy this algorithm?

Dense talking points:

- Yes, because edge is structural and live-tested.
- Strongest reason to trust: it attacks main bottleneck through market structure, not small tuning.
- Biggest weakness: market fill speed and timing after first Rocket sale.
- One more week:
  - **TODO: answer.**
- Adversarial strategy:
  - Scouts around factory.
  - Reposition to farthest corner before mega trade.
  - Disruptor-specific testing still TODO.
- Security observation:
  - Server used plaintext HTTP, exposing player keys on network.
  - We can show redacted/blurred key capture as a security lesson.
  - Frame professionally: "transport security matters"; do not disclose usable credentials.

Speaker notes:

> We would deploy the strategy because it is based on the strongest available edge: a rule-level economic mismatch. The remaining risk is execution risk, mainly market fill timing. We also learned an important security lesson: game infrastructure itself can become part of the adversarial surface. We should present that responsibly, with redaction, as a reminder that systems need secure transport even in competitions.

Final claim options:

- "We found the edge in the rules, turned it into code, and optimized execution until the strategy could buy the win before slower bots finished digging."
- "Resurrection did not win by mining harder; we won by understanding what the game was really pricing."
- "Our bot mined capital, traded the spread, and converted market structure into Rocket Parts."

## Q&A Prep

Likely question: Why not mine everything directly?

- Direct mining is bounded by travel, energy, cargo, and crafting chain depth.
- Arbitrage turns first Rocket Part into enough capital for the whole endgame.

Likely question: Is this robust or opportunistic?

- Honest answer: opportunistic strategy with robust engineering around it.
- If market edge disappears, baseline mining logic still exists, but the 90-second win thesis depends on market structure.

Likely question: What if market maker does not fill?

- Strategy can fallback, but competitiveness drops.
- This is main execution risk.

Likely question: Why build extra bots if speed matters?

- Non-factory bots raise holding capacity.
- Scouts/miners reduce tax pressure and support final execution.
- Factories help final crafting speed, but too many factories can be negative EV.

Likely question: What was hardest technically?

- Coordinating asynchronous jobs with partial websocket state while trading in parallel.
- Market fills only count after cargo updates confirm them.

Likely question: What would you improve next?

- **TODO: user answer.**

## Bright TODO List

- **TODO: Siddharth role.**
- **TODO: Akshat role.**
- **TODO: exact resource scoring formula.**
- **TODO: exact implemented behavior list.**
- **TODO: concrete pathing failure example/log.**
- **TODO: one-week improvement answer.**
- **TODO: final chosen one-sentence claim.**

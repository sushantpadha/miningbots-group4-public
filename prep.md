# MiningBots Spoken Presentation Prep

## 1. The Challenge

**Opening question:** What game were we actually playing?

At first, this looks like a game about mining bots.

But is it really just about mining?

Can you win by digging faster than everyone else?

Our answer was no.

We saw it as resource warfare with market rules.

The win condition is very specific.

We need 20 Rocket Parts in one factory.

Not spread across the map.

Not almost finished.

Not sitting in several bots.

One factory needs the full set.

So the real question became simple:

How do we turn limited starting resources into 20 Rocket Parts as fast as possible?

The game makes that hard.

The map is hidden.

Bots have limited energy.

Each bot can only do one job at a time.

Resources can block movement.

Prices change.

Holding too much value triggers tax.

Other bots can disrupt us.

And the algorithm has to make decisions on its own, in real time.

So we did not treat this as a mining race.

We treated it as a capital allocation race.

One analogy helped us.

In a normal strategy game, the map is the battlefield.

Here, the map and the market are both the battlefield.

The miners and scouts are the army.

Granite is the supply line.

Rocket Parts are the decisive weapon.

The goal is not beautiful mining.

The goal is fast conversion.

Can we turn small early capital into winning inventory before anyone else does?

That was our thesis.

## 2. The Game As A Market

**Question:** What does the game reward?

The game looks a bit like Minecraft.

But it plays more like commodities trading.

Every resource has two lives.

First, it is a physical object on the map.

Second, it is an asset in the market.

Granite is basically cash.

Ore is inventory.

Rocket Parts behave like a final financial product.

A basic bot might ask:

"What can I mine next?"

A better question is:

"What is the cheapest path from what I have now to the win condition?"

That changes the strategy.

If we can mine raw materials and sell them, why craft every intermediate by hand?

If the market sells the slow parts, why spend all our time making them?

Why not convert mined resources into Granite, then buy the parts that take too long to craft?

Think of it like foreign exchange.

We start with a weak local currency: whatever raw materials we can mine.

We convert that into Granite.

Then we use Granite to buy scarce strategic assets.

But we cannot just sit on cash forever.

Holding tax punishes that.

So the question is not "How rich can we get?"

The question is:

"When do we convert cash into Rocket Parts before tax eats the advantage?"

## 3. The Exploit And The Limits

**Question:** Where is the edge?

Our main edge was Rocket Part arbitrage.

The rough plan was:

1. Mine about 900 Granite, or enough high-value raw material to match it.
2. Sell and buy into the ingredients for one Rocket Part.
3. Craft one Rocket Part.
4. Sell that Rocket Part for around 600,000 Granite.
5. Use that Granite to buy the ingredients for all 20 Rocket Parts.
6. Craft the final set fast.
7. Move all Rocket Parts into one factory and win.

The simple version is this:

We do not climb the mountain.

We use the first rock we find to buy the helicopter.

That is the whole trick.

A naive bot wastes time in predictable ways.

It mines the whole recipe tree manually.

It crafts every intermediate.

It ignores market spreads.

It splits materials across factories.

It waits too long to build more capacity.

It gets rich, then loses value to holding tax.

So what makes this hard?

Can the first Rocket Part sell fast enough?

Can we avoid holding too much Granite for too long?

Can we make sure the final parts end up in one factory?

Can we trust partial websocket updates?

Can we handle async jobs without double-assigning bots?

Can we survive enemy disruption near the factory cluster?

Can bad timing turn profit into dead cargo?

Those are the real risks.

So we had fallback questions too.

What if the market stalls?

Then we fall back to mining and crafting.

What if tax becomes dangerous?

Then we spend on scouts and miners to raise our production floor.

What if final crafting is too slow?

Then we build more factories.

What if the enemy finds our factory?

Then we scout the perimeter and relocate if needed.

The exploit is strong, but it is not magic.

It only works if timing, capacity, and transfers are handled correctly.

## 4. How We Worked

**Question:** How did we divide the problem?

We split the work like a trading desk.

One person owned the win thesis and deployment call.

One person studied recipes, prices, tax, and market fills.

One person tested the arbitrage assumptions.

One person owned bot behavior and the decision loop.

One person handled websocket data, configs, actions, and tests.

One person focused on fallback plans and failure modes.

The working rhythm was simple.

Start from the objective.

Test one hypothesis at a time.

Keep the baseline bot as a benchmark.

Compare the trade bot against regular bots.

Trust logs over opinions.

The decision rule was blunt:

If a feature helped us reach 20 Rocket Parts faster, keep it.

If it only made the code look nicer, cut it.

That kept us focused.

## 5. Our Alpha

**Question:** What did we discover that changed the strategy?

The key insight was this:

Rocket Part price was disconnected from component cost.

Before that insight, the plan looked normal.

Mine raw materials.

Craft the whole chain.

Slowly reach 20 Rocket Parts.

After that insight, the first Rocket Part changed meaning.

It was not just 1 out of 20.

It was a capital raise.

It could turn a small mined base into a full endgame budget.

An analogy:

The first Rocket Part is not the product.

It is the IPO.

We looked for evidence.

What does it cost to build one Rocket Part from direct inputs?

Can we sell it near 600,000 Granite?

After selling it, can we afford the basket for 20 Rocket Parts?

Does this beat mining and crafting the full chain?

The failed assumption was:

"More mining always helps."

The better assumption was:

"Mining matters until it funds the first arbitrage."

After that, the market does more work than the pickaxe.

## 6. How The Algorithm Works

**Question:** What does the bot actually do?

The decision loop is direct.

First, it reads the config.

That includes the map, recipes, prices, and tax settings.

Then it tracks our bots, cargo, current jobs, and known resources.

Early on, it builds scouts and miners when we can afford them.

Then it mines Granite or the best raw material to sell.

It sells raw resources and buys intermediates for the first Rocket Part.

It crafts that Rocket Part.

Then it sells the Rocket Part when the market value is high.

After the sale, it spends the capital.

It builds capacity.

That means scouts, miners, and then factories.

Then it buys the ingredients for 20 Rocket Parts.

It crafts in parallel.

Finally, it transfers all Rocket Parts into one assembler factory.

That last detail matters.

What happens if we have 20 parts, but they are split across factories?

We still have not won.

So consolidation is part of the strategy, not cleanup.

The resource scoring is simple:

Pick the resource by value per energy.

Not by emotional attachment.

Granite is useful because it is cash.

A rare ore with a better market price may be even better cash.

The bot should mine whichever resource gets us to the first Rocket kit fastest.

We also added guardrails.

Do not give a job to a busy bot.

Do not hardcode the market or config.

Do not buy the huge final kit before there is a tax and capacity plan.

Do not leave final Rocket Parts split.

If the market is dead, go back to normal mining.

The trade-off is clear.

The baseline bot is steady.

Our bot is more complex.

But the upside is much higher.

The analogy we used was:

Baseline plays checkers on the map.

We play chess on the balance sheet.

## 7. Build, Test, Iterate

**Question:** How did we improve the bot without guessing?

We kept the regular bot as a baseline.

Then we added the trade bot separately.

We wired the market websocket.

We added a market book.

We added a planner for the first Rocket flip.

We added post-sale buying.

We added scouts, miners, and factories for capacity.

We added fallback behavior when market data was stale.

Then we repeated the same loop.

Run the bot.

Inspect the logs.

Find the bottleneck.

Was it mining?

Was it market fills?

Was it tax?

Was it crafting?

Was it transfer?

Change the smallest thing.

Run it again against the baseline.

Some changes paid off.

Early miners and scouts gave faster seed capital and better production.

Later factories made final crafting faster.

The market watchdog helped when trade data stopped updating.

Direct intermediate buys skipped slow parts of the recipe chain.

The point was not to make the bot elegant.

The point was to remove the slowest thing in front of the win condition.

## 8. Why We Think It Can Win

**Question:** Why should this beat a normal bot?

First, it attacks the main bottleneck.

Mining the full Rocket chain is slow.

Buying intermediates after the arbitrage is faster.

Second, the payoff is nonlinear.

One Rocket Part can fund twenty.

That is not a small improvement.

That changes the phase of the game.

Third, the plan has a fallback.

If the market fails, the bot does not freeze.

It returns to mining and crafting behavior.

Fourth, the capacity plan helps with tax.

We build bots around the capital spike so we are not just holding a giant Granite balance.

Fifth, the final phase can run in parallel.

Extra factories turn inventory into Rocket Parts faster.

The risks are still real.

Will market fills arrive fast enough?

Will an enemy punish our factory cluster?

Will holding tax hurt if timing is bad?

Those are the weak points.

But the biggest edge is also clear.

We are not trying to be the best miner.

We are trying to be the first player with enough capital to buy victory.

## 9. Final Verdict

**Question:** Would we deploy this algorithm?

Yes.

The strongest reason is that it exploits structural mispricing.

It is not just a small mining optimization.

The biggest weakness is liquidity.

If the first Rocket sale does not happen, or happens too late, the plan loses speed.

The lesson is broader than this game.

In adversarial systems, the best path is often not the direct path.

Map control matters.

But market structure can matter more.

Winning means understanding the economy, not just the mechanics.

So our final claim is:

We keep the old mining bot as a fallback.

But we use the market as a shortcut.

We sell safe raw surplus.

We buy slow intermediates.

We finish faster.

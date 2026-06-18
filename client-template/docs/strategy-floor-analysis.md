# Where the time goes — floor analysis (1-miner base, k20≈4058)

After the 1-miner win, profiled the assembler to find the next lever. Metric =
ticks. Logs preserved in `analysis/logs/`.

## The two halves

| phase | ticks | bound by | headroom |
|---|---|---|---|
| ramp (0 → 1st Rocket, k1) | ~1300-1700 | when the adv miner gets built (its 10 Steel + 10 Composite must craft first) | some — assembler idles 12-17% |
| crunch (1st → 20th, k1→k20) | ~2400-2800 | assembler **crafting energy** | ~none |

## Crunch is at the floor

During the crunch the assembler is energy-**saturated**: near-max energy only
**2-3 %** of ticks, near-zero ~30 %. Raws never starve (Unob/Silicon/Vib held-zero
0-3 %). Reactor/Circuit are held-zero 67-74 % only because they're crafted and
instantly consumed into a Rocket (just-in-time). So one factory crafts the chain
about as fast as physics allows. The only structural speedup — a 2nd factory —
is a dead end (exp4: 400-Vib price unaffordable). **No cheap crunch win exists.**

## Ramp has a small, real inefficiency

The assembler idles 12-17 % of the ramp (full energy, not crafting). When it idles,
the missing input is **Copper (13-24 %) and Adamantite (4-15 %)** — Steel's
1-each inputs — while **Granite (3-each) is rarely missing**. The miner chases
high-demand Granite (30 needed for 10 Steel) and under-delivers the low-volume
Copper/Adam, so Steel can't craft → idle → adv miner built late → first Rocket late.

k1 swings 902-2531 mostly from this + map resource proximity.

## The remaining lever (proposed, not yet done)

Bias early mining toward the **blocking** (least-held) input of the next recipe
instead of the bulk input. Evidence-backed, but:
- touches the core mine-selection pred (`PickMinerGoal`) — regression risk;
- best case shaves the ramp idle ≈ a few hundred ticks (~3-5 % of k20), since the
  crunch (the bigger half) can't move.

Verdict: 1-miner (k20≈4058, −26 % vs the old 5460) is at/near the single-factory
optimum. The ramp-balance tweak is the only evidence-based gain left and is
modest + risky — worth an A/B only if held to "keep solely if it beats 4058."

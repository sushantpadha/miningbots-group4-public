#!/usr/bin/env bash
# Autonomous strategy loop. Cycles strategy variants through run_healthy.sh,
# parses k20/peak via wintime, appends one summary line per game to RESULTS.
# Retries the server forever (run_healthy already retries liveness 8x/run).
# Stop with: touch /tmp/mb_auto.stop   (or pkill -f autoloop.sh)
set -u
cd "/media/hp/New Volume4/Programming/LearnCpp/miningbots-group4/client-template"
RESULTS=${RESULTS:-/tmp/mb_auto.results}
RUNSECS=${RUNSECS:-480}
ITERS=${ITERS:-200}
STOP=/tmp/mb_auto.stop
rm -f "$STOP"

# label|env  — edit freely; loop re-reads array each iteration start.
# FINDING (2026-06-17): issuing ANY market trade (buy_silicon/buy_interm/mkt_pump)
# freezes the game — 5/5 trade games stalled (wd>=9) vs 4/4 clean no-trade wins,
# interleaved on the same server. Market = trap. Baseline-only from here.
VARIANTS=(
  "baseline|"
)

echo "# autoloop start $(date -u +%H:%M:%S) variants=${#VARIANTS[@]}" >> "$RESULTS"
for i in $(seq 1 "$ITERS"); do
  [ -f "$STOP" ] && { echo "# STOP file seen, exit at iter $i" >> "$RESULTS"; break; }
  idx=$(( (i-1) % ${#VARIANTS[@]} ))
  entry="${VARIANTS[$idx]}"
  label="${entry%%|*}"; env="${entry#*|}"
  log="/tmp/mb_auto_${label}_${i}.log"
  echo "# iter $i label=$label env='$env' $(date -u +%H:%M:%S)" >> "$RESULTS"
  # run_healthy: join-first, restart only if stale. env applied to the bot.
  env $env FORCE_RESTART=0 RUNSECS="$RUNSECS" LOG="$log" bash tools/run_healthy.sh >/dev/null 2>&1
  # parse
  line=$(python3 tools/wintime.py "$log" 2>/dev/null | tail -1)
  peak=$(echo "$line" | grep -oE "peak= *[0-9]+" | grep -oE "[0-9]+")
  k20=$(echo "$line"  | grep -oE "k20=[0-9—-]+" | sed 's/k20=//')
  ticks=$(echo "$line"| grep -oE "ticks=[0-9]+" | grep -oE "[0-9]+")
  rate=$(echo "$line" | grep -oE "rate=[0-9.-]+" | sed 's/rate=//')
  wd=$(grep -caE "stall watchdog" "$log" 2>/dev/null)
  buys=$(grep -caE "factory → BUY" "$log" 2>/dev/null)
  printf 'RESULT iter=%-3s %-11s peak=%-3s k20=%-6s ticks=%-5s rate=%-5s wd=%-3s buys=%s\n' \
    "$i" "$label" "${peak:-?}" "${k20:-—}" "${ticks:-0}" "${rate:-?}" "${wd:-0}" "${buys:-0}" >> "$RESULTS"
done
echo "# autoloop done $(date -u +%H:%M:%S)" >> "$RESULTS"

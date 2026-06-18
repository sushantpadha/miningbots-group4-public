#!/usr/bin/env bash
# Play N healthy games back-to-back, RUNSECS each, and print a one-line summary
# per game: peak rockets, #factories built, refinery craft events, binding raw
# (lowest non-zero raw at the assembler at end), and rocket-milestone timings.
# Distribution over games — single games vary wildly by map/server timing.
set -u
cd "/media/hp/New Volume4/Programming/LearnCpp/miningbots-group4/client-template"
N=${N:-3}
RUNSECS=${RUNSECS:-260}
OUT=${OUT:-/tmp/mb_batch}
: > "$OUT.summary"

for g in $(seq 1 "$N"); do
  LOG="$OUT.g$g.log"
  echo "=== game $g/$N → $LOG ==="
  LOG="$LOG" RUNSECS="$RUNSECS" bash tools/run_healthy.sh > "$OUT.g$g.run" 2>&1
  # --- extract metrics ---
  fids=$(grep -oE '"variant":"kFactoryBot"' "$LOG" | wc -l) # not unique; use ids
  fids=$(grep -oE '"id":[0-9]+,"player_id":[0-9]+,"position":\{[^}]*\},"variant":"kFactoryBot"' "$LOG" \
         | grep -oE '"id":[0-9]+' | grep -oE '[0-9]+' | sort -u)
  nfac=$(echo "$fids" | grep -c .)
  peak=$(grep -oE '"id":10,"amount":[0-9]+' "$LOG" | grep -oE '[0-9]+$' | sort -n | tail -1)
  refcraft=$(grep -c "refinery .* → Craft" "$LOG")
  ticks=$(grep -c kTickUpdate "$LOG")
  watchdog=$(grep -c "stall watchdog" "$LOG")
  # assembler = factory with highest rocket peak
  asm=""; asmpk=-1
  for f in $fids; do
    pk=$(grep -oE "\"id\":$f[^]]*\]" "$LOG" | grep -oE '"id":10,"amount":[0-9]+' | grep -oE '[0-9]+$' | sort -n | tail -1)
    pk=${pk:-0}; if [ "$pk" -gt "$asmpk" ]; then asmpk=$pk; asm=$f; fi
  done
  # binding raw = lowest-held raw id among {0,1,2,3,4,5} in assembler final cargo
  bind=$(grep -oE "\"id\":$asm[^]]*\]" "$LOG" | tail -1 \
         | grep -oE '"id":[0-5],"amount":[0-9]+' | sort -t: -k3 -n | head -1)
  printf 'game %s: rockets=%s factories=%s refCraft=%s ticks=%s watchdog=%s asmBindRaw=[%s]\n' \
    "$g" "${peak:-0}" "$nfac" "$refcraft" "$ticks" "$watchdog" "$bind" | tee -a "$OUT.summary"
done
echo "=== BATCH DONE ==="; cat "$OUT.summary"

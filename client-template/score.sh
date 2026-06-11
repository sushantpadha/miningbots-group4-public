#!/bin/sh
# Print a quick scoreboard for the current arena run (names a,b,c).
for n in a b c; do
  f="/tmp/mb_$n.log"
  [ -f "$f" ] || continue
  ticks=$(grep -c kTickUpdate "$f")
  end=$(grep -oE 'kEndInWin|kEndInLoss|kEndInDraw' "$f" | tail -1)
  # latest factory cargo line
  fc=$(grep -oE '"variant":"kFactoryBot"[^]]*"cargo":\[[^]]*\]' "$f" | tail -1 \
        | grep -oE '"id":[0-9]+,"amount":[0-9]+' | tr '\n' ' ')
  # distinct mining bot ids ever seen (fleet size incl. built)
  miners=$(grep -oE '"id":[0-9]+,"player_id":[0-9]+,"position":\{[^}]*\},"variant":"kMiningBot"' "$f" \
            | grep -oE '^"id":[0-9]+' | sort -u | wc -l)
  pb=$(grep -c 'PathBlocked' "$f")
  builds=$(grep -c '"action":"kBuildBot","status":"kCompleted"' "$f")
  printf '%-3s ticks=%-5s miners=%-2s builds=%-2s pathblk=%-4s end=%-10s factory=[%s]\n' \
         "$n" "$ticks" "$miners" "$builds" "$pb" "${end:-running}" "$fc"
done

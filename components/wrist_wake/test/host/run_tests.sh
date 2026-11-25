#!/bin/bash
# Host tests: synthetic cases + replay of real recordings (test/data/*.csv).
set -e
cd "$(dirname "$0")"
OUT=${TMPDIR:-/tmp}
cc -O2 -Wall -I../../include gesture_test.c ../../src/wrist_gesture.c -lm -o "$OUT/wrist_gt"
cc -O2 -Wall -I../../include replay.c ../../src/wrist_gesture.c -lm -o "$OUT/wrist_replay"
"$OUT/wrist_gt"
echo "--- real recordings"
fail=0
for f in ../data/*.csv; do
  hdr=$(head -1 "$f"); want=$(echo "$hdr" | sed -E 's/.*expect=([A-Z]+).*/\1/'); prev=$(echo "$hdr" | sed -E 's/.*prev_up=([-0-9.]+).*/\1/')
  got=$("$OUT/wrist_replay" "$prev" < "$f")
  if [ "${got:0:6}" = "$want" ]; then s=ok; else s="<-- FAIL"; fail=$((fail+1)); fi
  printf "%-42s %-6s %s %s\n" "$(basename "$f" .csv)" "$want" "$got" "$s"
done
[ $fail -eq 0 ] && echo "REAL DATA: ALL PASSED" || { echo "REAL DATA: $fail FAILED"; exit 1; }

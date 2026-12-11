#!/usr/bin/env bash
# Compiles every bench/*.c at -O0 and -O1, checks both print the same result,
# and reports static assembly size, stack-memory operands and run time.
set -eu
MINICC=${1:-build/minicc}
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

best_time() {  # best of 3 wall-clock runs, in seconds
  local best=""
  for _ in 1 2 3; do
    local s e t
    s=$(date +%s.%N); "$1" > "$tmp/out"; e=$(date +%s.%N)
    t=$(echo "$e - $s" | bc)
    if [ -z "$best" ] || [ "$(echo "$t < $best" | bc)" = 1 ]; then best=$t; fi
  done
  printf "%.3f" "$best"
}

printf "%-10s %18s %18s %16s %9s\n" program "asm instr O0/O1" "mem operands O0/O1" "time O0/O1 (s)" speedup
for src in bench/*.c; do
  name=$(basename "$src" .c)
  for o in O0 O1; do
    "$MINICC" -$o --stats "$src" -o "$tmp/$name.$o" 2> "$tmp/$name.$o.stats"
  done
  "$tmp/$name.O0" > "$tmp/a"; "$tmp/$name.O1" > "$tmp/b"
  cmp -s "$tmp/a" "$tmp/b" || { echo "$name: outputs differ!"; exit 1; }
  i0=$(grep "assembly instructions" "$tmp/$name.O0.stats" | awk '{print $3}')
  i1=$(grep "assembly instructions" "$tmp/$name.O1.stats" | awk '{print $3}')
  m0=$(grep "stack-memory operands" "$tmp/$name.O0.stats" | awk '{print $3}')
  m1=$(grep "stack-memory operands" "$tmp/$name.O1.stats" | awk '{print $3}')
  t0=$(best_time "$tmp/$name.O0"); t1=$(best_time "$tmp/$name.O1")
  printf "%-10s %18s %18s %16s %8.2fx\n" "$name" "$i0/$i1" "$m0/$m1" "$t0/$t1" "$(echo "$t0 / $t1" | bc -l)"
done

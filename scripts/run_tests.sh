#!/usr/bin/env bash
# Regression runner: every tests/*.c is compiled at -O0 and -O1 and its output
# must equal tests/*.expected; every tests/errors/*.c must be rejected with the
# message given on its first line.
set -u
MINICC=${1:-build/minicc}
cd "$(dirname "$0")/../tests" || exit 1
case "$MINICC" in /*) ;; *) MINICC="../$MINICC" ;; esac
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

pass=0; fail=0
for src in *.c; do
  name=${src%.c}
  for level in -O0 -O1; do
    if "$MINICC" "$level" "$src" -o "$tmp/$name" 2>"$tmp/err" && \
       timeout 20 "$tmp/$name" > "$tmp/out" && diff -q "$tmp/out" "$name.expected" > /dev/null; then
      pass=$((pass + 1)); echo "ok    $name $level"
    else
      fail=$((fail + 1)); echo "FAIL  $name $level"
      cat "$tmp/err"
      [ -f "$tmp/out" ] && diff "$tmp/out" "$name.expected" | head -10
    fi
  done
done

for src in errors/*.c; do
  want=$(head -1 "$src" | sed 's#^// expect-error: ##')
  actual=$("$MINICC" "$src" -o "$tmp/e" 2>&1)
  status=$?
  if [ $status -ne 0 ] && [[ "$actual" == *"$want"* ]]; then
    pass=$((pass + 1)); echo "ok    $src"
  else
    fail=$((fail + 1)); echo "FAIL  $src (wanted: $want, got: $actual)"
  fi
done

echo "$pass passed, $fail failed"
[ $fail -eq 0 ]

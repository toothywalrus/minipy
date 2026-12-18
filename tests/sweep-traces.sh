#!/bin/sh
# Every program in tests/run, tests/cycles and examples through every
# --trace-* mode, with the build given (make sweep uses
# ./minipy-asan): a
# run may stop with a program error (status 1) but never crash, and its
# output must be valid JSON (python3 reads it). A program with a line
# "# not swept" is left out: its traces would be too long to read back.
# Usage:
#   sh tests/sweep-traces.sh ./minipy-asan
MINIPY=${1:-./minipy-asan}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
runs=0 bad=0
for f in tests/run/*.py tests/cycles/*.py examples/*.py; do
    grep -q '^# not swept' "$f" && continue
    for m in --trace-eval --trace-heap --trace-ops --trace-int --trace-str --trace-list \
             --trace-dict --trace-names --trace-gc --trace-collect --trace-gens --trace-pool \
             --trace-vm --trace-compile; do
        runs=$((runs + 1))
        "$MINIPY" "$m" "$f" > "$tmp/out" 2> "$tmp/err"
        st=$?
        if [ "$st" -gt 1 ] || grep -q "AddressSanitizer\|runtime error" "$tmp/err"; then
            echo "CRASH ($st): $MINIPY $m $f"
            head -5 "$tmp/err"
            bad=$((bad + 1))
        elif [ "$st" -eq 0 ] && ! python3 -c 'import json, sys; json.load(open(sys.argv[1], encoding="utf-8"))' "$tmp/out" 2> /dev/null; then
            echo "NOT JSON: $MINIPY $m $f"
            bad=$((bad + 1))
        fi
    done
done
echo "$runs runs, $bad bad"
[ "$bad" -eq 0 ]

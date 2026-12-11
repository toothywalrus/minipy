#!/bin/sh
# Records every output lesson 15 of the course ("What reference counting
# cannot free") shows, from minipy at a tag and the python3 on PATH
# (CPython 3.15.2, 64-bit, default build).
#
#   sh tools/record_lesson15.sh OUTDIR [REF]
#
# REF defaults to lesson-15. Builds REF in a temporary directory, copies
# tools/lesson15/ex and cpy into it, and runs there each command the
# lesson shows. OUTDIR gets one transcript per block ("$ command", then its
# stdout and stderr) and trace.json, the figure. With CPYTHON set to a
# CPython v3.15.2 checkout, it also writes OUTDIR/index.md from
# tools/lesson15/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-15}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l15.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/index.md "$OUT"/trace.json
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
cd "$WORK"
make -s minipy minipy-debug
cp -R "$HERE/lesson15/ex" "$HERE/lesson15/cpy" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

./minipy --trace-gc examples/cycle.py > "$OUT/trace.json"
F=$OUT/cycle.txt; run ./minipy --refs examples/cycle.py
F=$OUT/refs.txt
for p in self-list two-lists dict-tuple loop broken; do
    run ./minipy --refs tests/cycles/$p.py
done
F=$OUT/alive.txt; run ./minipy-debug --refs tests/cycles/dict-tuple.py
F=$OUT/after.txt
for p in self-list two-lists dict-tuple loop broken; do
    run python3 cpy/after.py tests/cycles/$p.py
done
F=$OUT/selfref.txt; run python3 cpy/selfref.py
F=$OUT/exc.txt;     run python3 cpy/exc.py
F=$OUT/except.txt;  run "python3 -m dis cpy/except.py | grep -E '_NAME +1 \\(e\\)'"
F=$OUT/module.txt;  run python3 cpy/module.py
F=$OUT/weak.txt;    run python3 cpy/weak.py

F=$OUT/tests.txt
run "make -s test; make -s check | tail -4; make -s compare-run | tail -1"
run "ls tests/run/*.py tests/cycles/*.py | wc -l"
run "make -s sweep"

for n in 1 2 3; do
    F=$OUT/ex$n.txt
    run ./minipy --refs ex/ex$n.py
    run python3 cpy/after.py ex/ex$n.py
done
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson15/gen.py" "$WORK" "$CPYTHON" "$OUT" "$REF" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

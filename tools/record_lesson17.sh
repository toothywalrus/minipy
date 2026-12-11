#!/bin/sh
# Records every output lesson 17 of the course ("Generations")
# shows, from minipy at a tag and the python3 on PATH (CPython 3.15.2,
# 64-bit, default build).
#
#   sh tools/record_lesson17.sh OUTDIR [REF]
#
# REF defaults to lesson-17. Builds REF in a temporary directory, copies
# tools/lesson17 into it, and runs there each command the lesson shows.
# OUTDIR gets one transcript per block ("$ command", then its stdout and
# stderr) and trace.json, the figure. With CPYTHON set to a CPython
# v3.15.2 checkout, it also writes OUTDIR/index.md from
# tools/lesson17/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-17}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l17.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/index.md "$OUT"/trace.json
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
cd "$WORK"
make -s minipy
cp -R "$HERE/lesson17/ex" "$HERE/lesson17/cpy" .
cp "$HERE/lesson17/captions.py" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

./minipy --trace-gens examples/gens.py > "$OUT/trace.json"
F=$OUT/old.txt
run ./minipy tests/cycles/gens-old.py
run python3 tests/cycles/gens-old.py
F=$OUT/which.txt
run python3 cpy/which.py
run ./minipy --gc-stats ex/which.py
F=$OUT/shortlived.txt
run python3 cpy/shortlived.py
run ./minipy --gc-stats ex/shortlived.py
F=$OUT/auto.txt
run ./minipy --gc-stats tests/cycles/gens-auto.py
run python3 tests/cycles/gens-auto.py
F=$OUT/churn.txt
run /usr/bin/time -p ./minipy --gc-stats ex/churn.py
run /usr/bin/time -p ./minipy --gc-stats ex/churn-full.py
F=$OUT/churn-cpy.txt
run /usr/bin/time -p python3 cpy/stats.py ex/churn.py
run /usr/bin/time -p python3 cpy/stats.py ex/churn-full.py
F=$OUT/functions.txt
run ./minipy tests/run/gc-functions.py
run python3 tests/run/gc-functions.py
F=$OUT/errors.txt
for p in err-gc-generation err-gc-type err-gc-args err-gc-unknown; do
    run ./minipy tests/run/$p.py
done

F=$OUT/tests.txt
run "make -s test; make -s check | tail -4; make -s compare-run | tail -1"
run "ls tests/run/*.py tests/cycles/*.py | wc -l"
run "make -s sweep"

F=$OUT/ex1.txt
run ./minipy ex/ex1.py
run python3 ex/ex1.py
F=$OUT/ex2.txt
run "./minipy --trace-gens ex/ex2.py | python3 captions.py Unreachable"
F=$OUT/ex3.txt
run ./minipy ex/ex3.py
run python3 ex/ex3.py
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson17/gen.py" "$WORK" "$CPYTHON" "$OUT" "$REF" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

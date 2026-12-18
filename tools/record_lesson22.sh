#!/bin/sh
# Records every output lesson 22 of the course ("The evaluation
# loop")
# shows, from minipy at a tag and the python3 on PATH (CPython 3.15.2).
#
#   sh tools/record_lesson22.sh OUTDIR [REF]
#
# REF defaults to lesson-22. Builds REF in a temporary directory, copies
# tools/lesson22 into it, and runs there each command the lesson shows.
# OUTDIR gets one transcript per block ("$ command", then its stdout and
# stderr) and trace.json, the figure. With CPYTHON set to a CPython
# v3.15.2 checkout, it also writes OUTDIR/index.md from
# tools/lesson22/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-22}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l22.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/index.md "$OUT"/trace.json
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
cd "$WORK"
make -s minipy
cp -R "$HERE/lesson22/ex" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

./minipy --trace-vm ex/calls.py | python3 ex/trace.py > "$OUT/trace.json"
F=$OUT/err.txt; run "./minipy ex/ex1.py"; run "python3 ex/ex1.py"
sed -i.bak 's|File "/.*/ex/|File "ex/|' "$F"; rm "$F.bak"   # not the temporary directory
F=$OUT/const.txt
run "./minipy tests/run/const-once.py"
run "./minipy --walk tests/run/const-once.py"
run "python3 -W ignore tests/run/const-once.py"
F=$OUT/late.txt
run "cat tests/run/err-late-count.py"
run "./minipy tests/run/err-late-count.py"
run "./minipy --walk tests/run/err-late-count.py"
F=$OUT/speed.txt
for c in "./minipy --walk" ./minipy python3; do
    run "/usr/bin/time -l $c ex/loop.py 2>&1 | grep -E '^[0-9]|instructions'"
done
F=$OUT/ex1.txt; run "./minipy --dis ex/ex1.py"
F=$OUT/ex3.txt
run "python3 ex/straight.py > straight.py"
run "./minipy --gc-stats straight.py"
run "cat ex/ex3.py"
run "./minipy --gc-stats ex/ex3.py"
F=$OUT/walk.txt; run "python3 tests/compare-walk.py ./minipy"
F=$OUT/tests.txt
if [ -z "$QUICK" ]; then
    run "make -s test; make -s check | tail -7; make -s compare-run | tail -1; make -s sweep"
fi
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson22/gen.py" "$WORK" "$CPYTHON" "$OUT" "$REF" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

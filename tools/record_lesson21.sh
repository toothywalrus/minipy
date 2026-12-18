#!/bin/sh
# Records every output lesson 21 of the course ("The compiler")
# shows, from minipy at a tag and the python3 on PATH (CPython 3.15.2).
#
#   sh tools/record_lesson21.sh OUTDIR [REF]
#
# REF defaults to lesson-21. Builds REF in a temporary directory, copies
# tools/lesson21 into it, and runs there each command the lesson shows.
# OUTDIR gets one transcript per block ("$ command", then its stdout and
# stderr) and trace.json, the figure. With CPYTHON set to a CPython
# v3.15.2 checkout, it also writes OUTDIR/index.md from
# tools/lesson21/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-21}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l21.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/index.md "$OUT"/trace.json
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
cd "$WORK"
make -s minipy
cp -R "$HERE/lesson21/ex" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

./minipy --trace-compile ex/branch.py | python3 ex/trace.py > "$OUT/trace.json"
for n in aug loop values ex1 ex2 ex3; do
    F=$OUT/$n.txt; run "./minipy --dis ex/$n.py"
done
F=$OUT/opt.txt; run "./minipy --dis ex/opt.py"; run "python3 -m dis ex/opt.py"
F=$OUT/compare.txt
run "python3 tests/compare-codegen.py ./minipy"
run "python3 tests/fuzz-codegen.py ./minipy 4 500"
F=$OUT/tests.txt
if [ -z "$QUICK" ]; then
    run "make -s test; make -s check | tail -7; make -s compare-run | tail -1"
fi
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson21/gen.py" "$WORK" "$CPYTHON" "$OUT" "$REF" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

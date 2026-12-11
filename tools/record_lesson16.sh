#!/bin/sh
# Records every output lesson 16 of the course ("A cycle collector")
# shows, from minipy at a tag and the python3 on PATH (CPython 3.15.2,
# 64-bit, default build).
#
#   sh tools/record_lesson16.sh OUTDIR [REF]
#
# REF defaults to lesson-16.1. Builds REF in a temporary directory, copies
# tools/lesson16 into it, and runs there each command the lesson shows.
# OUTDIR gets one transcript per block ("$ command", then its stdout and
# stderr) and trace.json, the figure. With CPYTHON set to a CPython
# v3.15.2 checkout, it also writes OUTDIR/index.md from
# tools/lesson16/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-16.1}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l16.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/index.md "$OUT"/trace.json
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
cd "$WORK"
make -s minipy
cp -R "$HERE/lesson16/ex" "$HERE/lesson16/cpy" .
cp "$HERE/lesson16/gcsize.c" "$HERE/lesson16/captions.py" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

./minipy --trace-collect examples/collect.py > "$OUT/trace.json"
F=$OUT/collect.txt
run ./minipy examples/collect.py
run python3 examples/collect.py
F=$OUT/order.txt
run "./minipy --trace-collect tests/cycles/collect-order.py | python3 captions.py 'goes back'"
F=$OUT/kept.txt
run "./minipy --trace-collect tests/cycles/collect-kept.py | python3 captions.py delete_garbage"
run "./minipy --trace-collect tests/cycles/collect-kept.py | python3 captions.py 'still alive'"
F=$OUT/collects.txt
for p in collect collect-ints; do
    run ./minipy tests/cycles/$p.py
    run python3 tests/cycles/$p.py
done
F=$OUT/refs.txt
for p in self-list two-lists dict-tuple loop; do
    run ./minipy --refs tests/cycles/$p.py
done
F=$OUT/errors.txt
for p in err-import err-gc-name err-gc-before; do
    run ./minipy tests/run/$p.py
done
F=$OUT/ast.txt; run "python3 tests/compare-ast.py ./minipy | grep -A2 -E '^(same|error) +tests/parse/(err-)?import' | grep -E 'import|minipy:|CPython:'"
F=$OUT/tracked.txt; run python3 cpy/tracked.py
F=$OUT/size.txt
run python3 cpy/size.py
run "cc -std=c11 -Isrc -o gcsize gcsize.c && ./gcsize"
F=$OUT/leak.txt
cp ex/leakgc.c tests/refbugs/
run make -s tests/refbugs/leakgc-debug
run tests/refbugs/leakgc-debug

F=$OUT/tests.txt
run "make -s test; make -s check | tail -4; make -s compare-run | tail -1"
run "ls tests/run/*.py tests/cycles/*.py | wc -l"
run "make -s sweep"

F=$OUT/ex1.txt
run ./minipy ex/ex1.py
run python3 ex/ex1.py
F=$OUT/ex2.txt
run ./minipy --refs ex/ex2.py
run python3 ex/ex2.py
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson16/gen.py" "$WORK" "$CPYTHON" "$OUT" "$REF" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

#!/bin/sh
# Records every output lesson 13 of the course ("Reference counting")
# shows, from minipy at a tag and the python3 on PATH (CPython 3.15.2,
# 64-bit, default build).
#
#   sh tools/record_lesson13.sh OUTDIR [REF [OLD]]
#
# REF defaults to lesson-13, OLD (the build that crashes on
# tests/run/free-deep.py) to lesson-12.1. Builds REF in a temporary
# directory and OLD in its old/, copies tools/lesson13/ex and cpy into it,
# and runs there each command the lesson shows. OUTDIR gets one transcript
# per block ("$ command", then its stdout and stderr) and trace.json, the
# figure. With CPYTHON set to a CPython v3.15.2 checkout, it also writes
# OUTDIR/index.md from tools/lesson13/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF [OLD]]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-13}
OLDREF=${3:-lesson-12.1}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l13.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/trace.json "$OUT"/index.md
mkdir "$WORK/old"
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
git -C "$REPO" archive "$OLDREF" | tar -x -C "$WORK/old"
cd "$WORK"
make -s minipy
make -s -C old minipy
cp -R "$HERE/lesson13/ex" "$HERE/lesson13/cpy" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

F=$OUT/example.txt
run ./minipy --refs examples/refs.py
./minipy --trace-heap examples/refs.py > "$OUT/trace.json"

F=$OUT/getrefcount.txt; run python3 cpy/getrefcount.py
F=$OUT/borrow.txt;      run python3 cpy/borrow.py

# The shell's report of the crash names the process id, which differs
# from run to run.
F=$OUT/crash.txt
run 'old/minipy tests/run/free-deep.py; echo "exit status $?"'
F=$OUT/deep.txt
run ./minipy --refs tests/run/free-deep.py
run python3 tests/run/free-deep.py

F=$OUT/tests.txt
run "make -s test; make -s check | tail -1; make -s compare-run | tail -1"
run "ls tests/run/*.py | wc -l"
run "make -s sweep"
run "make -s fuzz-eval"
run "make -s fuzz-dict"

F=$OUT/ex1.txt
run "./minipy --trace-heap ex/ex1.py | python3 -c 'import json, sys; [print(f[\"caption\"]) for f in json.load(sys.stdin)[\"frames\"] if f[\"caption\"].startswith((\"Line 4\", \"Line 5, c = 0: store\"))]'"
F=$OUT/ex2.txt
for n in 999 1000 2500; do run ./minipy --refs ex/ex2-$n.py; done
F=$OUT/ex3.txt
run "./minipy --trace-heap examples/del-name.py | python3 -c 'import json, sys; [print(f[\"caption\"]) for f in json.load(sys.stdin)[\"frames\"][7:10]]'"
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson13/gen.py" "$WORK" "$CPYTHON" "$OUT" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

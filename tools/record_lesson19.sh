#!/bin/sh
# Records every output lesson 19 of the course ("A small-object
# allocator") shows, from minipy at a tag and the python3 on PATH
# (CPython 3.15.2, 64-bit, default build).
#
#   sh tools/record_lesson19.sh OUTDIR [REF]
#
# REF defaults to lesson-19. Builds REF in a temporary directory, copies
# tools/lesson19 into it, and runs there each command the lesson shows.
# OUTDIR gets one transcript per block ("$ command", then its stdout and
# stderr) and trace.json, the figure. With CPYTHON set to a CPython
# v3.15.2 checkout, it also writes OUTDIR/index.md from
# tools/lesson19/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-19}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l19.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/index.md "$OUT"/trace.json
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
cd "$WORK"
make -s minipy minipy-debug
cp -R "$HERE/lesson19/ex" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

./minipy --trace-pool examples/pool.py > "$OUT/trace.json"
F=$OUT/cpython.txt
run "python3 -c 'import sysconfig as s; print([s.get_config_var(v) for v in (\"WITH_PYMALLOC\", \"WITH_MIMALLOC\", \"Py_GIL_DISABLED\")])'"
run "python3 -c 'import sys; sys._debugmallocstats()' 2>&1 | grep -E 'threshold|^class|^ {4}[0-3] |arena|pools \\*|headers|^Total'"
F=$OUT/mimalloc.txt
run "PYTHONMALLOC=mimalloc python3 -c 'import sys; sys._debugmallocstats()' 2>&1 | head -n 8"
run "PYTHONMALLOC=malloc python3 -c 'import sys; sys._debugmallocstats()' 2>&1 | grep -c 'size classes'"
F=$OUT/uaf.txt
run "make -s refbugs"
run "ASAN_OPTIONS=abort_on_error=0 MINIPY_MALLOC=malloc tests/refbugs/uaf-asan 2>&1 | grep -E 'ERROR|^READ|^freed|^ +#[0-3] ' | head -n 11"
run "ASAN_OPTIONS=abort_on_error=0 tests/refbugs/uaf-asan 2>&1 | grep -E 'ERROR|^READ|^freed|^ +#[0-3] ' | head -n 11"
F=$OUT/alloc.txt
# Run each way once untimed first: a freshly built binary's first run
# takes about 0.3 s longer on the recording machine, whatever it runs.
./minipy ex/churn.py > /dev/null
MINIPY_MALLOC=malloc ./minipy ex/churn.py > /dev/null
run /usr/bin/time -p ./minipy --alloc-stats ex/churn.py
run MINIPY_MALLOC=malloc /usr/bin/time -p ./minipy --alloc-stats ex/churn.py

F=$OUT/tests.txt
run "make -s test; make -s check | tail -7; make -s compare-run | tail -1"
run "ls tests/run/*.py tests/cycles/*.py | wc -l"
run "make -s sweep"

F=$OUT/ex1.txt
run "./minipy --trace-pool ex/ex1.py | python3 ex/last.py"
F=$OUT/ex2.txt
run "./minipy --trace-pool ex/ex2.py | python3 ex/last.py"
F=$OUT/ex3.txt
run "./minipy-debug --trace-pool examples/pool.py | python3 ex/last.py"
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson19/gen.py" "$WORK" "$CPYTHON" "$OUT" "$REF" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

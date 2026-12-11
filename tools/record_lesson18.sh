#!/bin/sh
# Records every output lesson 18 of the course ("Small ints, interning and
# immortal objects") shows, from minipy at a tag and the python3 on PATH
# (CPython 3.15.2, 64-bit, default build).
#
#   sh tools/record_lesson18.sh OUTDIR [REF]
#
# REF defaults to lesson-18. Builds REF in a temporary directory, and
# lesson-17 beside it as minipy-17, for the counts before sharing; copies
# tools/lesson18 into it, and runs there each command the lesson shows.
# OUTDIR gets one transcript per block ("$ command", then its stdout and
# stderr) and trace.json, the figure. With CPYTHON set to a CPython
# v3.15.2 checkout, it also writes OUTDIR/index.md from
# tools/lesson18/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-18}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l18.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/index.md "$OUT"/trace.json
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
mkdir "$WORK/l17"
git -C "$REPO" archive lesson-17 | tar -x -C "$WORK/l17"
make -s -C "$WORK/l17" minipy
cd "$WORK"
make -s minipy
cp l17/minipy minipy-17
cp -R "$HERE/lesson18/ex" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

./minipy --trace-heap examples/shared.py > "$OUT/trace.json"
F=$OUT/small.txt
run ./minipy tests/run/small-ints.py
run python3 tests/run/small-ints.py
F=$OUT/interning.txt
run ./minipy tests/run/interning.py
run python3 tests/run/interning.py
F=$OUT/consts.txt
run ./minipy ex/consts.py
run python3 ex/consts.py
F=$OUT/leak.txt
run "cc -DREF_DEBUG -Isrc -o leak-small ex/leak-small.c \$(ls src/*.c | grep -v main.c)"
run ./leak-small
run "make -s refbugs && tests/refbugs/leak-debug"
F=$OUT/count.txt
# Run each build once untimed: on the recording machine the first run of
# a freshly built binary takes about 0.3 s longer, whatever it runs.
./minipy-17 ex/count.py > /dev/null
./minipy ex/count.py > /dev/null
run /usr/bin/time -p ./minipy-17 --refs ex/count.py
run /usr/bin/time -p ./minipy --refs ex/count.py
F=$OUT/errors.txt
for p in err-sys-type err-sys-unknown; do
    run ./minipy tests/run/$p.py
done

F=$OUT/tests.txt
run "make -s test; make -s check | tail -4; make -s compare-run | tail -1"
run "ls tests/run/*.py tests/cycles/*.py | wc -l"
run "make -s sweep"

F=$OUT/ex1.txt
run ./minipy ex/ex1.py
run python3 ex/ex1.py
F=$OUT/ex3.txt
run ./minipy ex/ex3.py
run python3 ex/ex3.py
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson18/gen.py" "$WORK" "$CPYTHON" "$OUT" "$REF" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

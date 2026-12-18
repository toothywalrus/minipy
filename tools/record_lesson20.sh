#!/bin/sh
# Records every output lesson 20 of the course ("From trees to bytecode")
# shows, from minipy at a tag and the python3 on PATH (CPython 3.15.2).
#
#   sh tools/record_lesson20.sh OUTDIR [REF]
#
# REF defaults to lesson-20. Builds REF in a temporary directory, copies
# tools/lesson20 into it, and runs there each command the lesson shows.
# OUTDIR gets one transcript per block ("$ command", then its stdout and
# stderr) and trace.json, the figure. With CPYTHON set to a CPython
# v3.15.2 checkout, it also writes OUTDIR/index.md from
# tools/lesson20/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-20}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l20.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/index.md "$OUT"/trace.json
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
cd "$WORK"
make -s minipy
cp -R "$HERE/lesson20/ex" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

python3 ex/trace.py ex/down.py > "$OUT/trace.json" 2> /dev/null
F=$OUT/cpython.txt; run "python3 -m dis ex/squares.py"
F=$OUT/machine.txt; run "python3 ex/stackmachine.py ex/squares.py"
F=$OUT/units.txt
run "python3 -c \"code = compile(open('ex/squares.py').read(), '', 'exec').co_code; print(len(code), 'bytes:', code[:12].hex(' '), '...')\""
grep -c '^    X(' src/opcode.h | tr -d '\n' > "$OUT/nops.txt"
F=$OUT/opcodes.txt; run "python3 tests/compare-opcodes.py"
F=$OUT/asm.txt; run "./minipy --asm examples/countdown.asm"
F=$OUT/extended.txt
run "./minipy --asm tests/asm/extended.asm | sed -n '4,6p'"
run "./minipy --asm tests/asm/extended.asm | tail -4"
F=$OUT/errs.txt
for n in short depth; do
    run "cat tests/asm/err-$n.asm"
    run "./minipy --asm tests/asm/err-$n.asm"
done
F=$OUT/ex1.txt; run "python3 ex/depths.py"
F=$OUT/ex2.txt; run "./minipy --asm ex/swap.asm"
F=$OUT/ex2b.txt; run "python3 -c \"import dis; dis.dis('a, b = b, a')\""
F=$OUT/tests.txt
if [ -z "$QUICK" ]; then
    run "make -s test; make -s check | tail -7; make -s compare-run | tail -1"
fi
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson20/gen.py" "$WORK" "$CPYTHON" "$OUT" "$REF" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

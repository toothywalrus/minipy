#!/bin/sh
# Records every output lesson 12 of the course ("The evaluator, on
# objects") shows, from minipy at a tag and the python3 on PATH (CPython
# 3.15.2, 64-bit, default build).
#
#   sh tools/record_lesson12.sh OUTDIR [REF]      REF defaults to lesson-12.1
#
# Builds REF in a temporary directory, copies tools/lesson12/ex and cpy
# into it, and runs there each command the lesson shows. OUTDIR gets one
# transcript per block ("$ command", then its stdout and stderr) and
# trace.json, the figure. With CPYTHON set to a CPython v3.15.2 checkout,
# it also writes OUTDIR/index.md from tools/lesson12/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-12.1}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l12.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/trace.json "$OUT"/index.md
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
cd "$WORK"
make -s minipy
cp -R "$HERE/lesson12/ex" "$HERE/lesson12/cpy" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

F=$OUT/example.txt
run ./minipy examples/names.py
run python3 examples/names.py
run ./minipy --refs examples/names.py

./minipy --trace-names examples/names.py > "$OUT/trace.json"

F=$OUT/dis.txt;       run python3 -m dis examples/names.py
F=$OUT/module.txt;    run python3 cpy/module_dict.py; run python3 cpy/locals.py
F=$OUT/interned.txt;  run python3 cpy/interned.py
F=$OUT/table.txt
run "./minipy --trace-names examples/names.py | python3 cpy/slots.py"
run PYTHONHASHSEED=0 python3 cpy/names_table.py

F=$OUT/errors.txt
for t in err-del-twice err-del-unassigned err-del-name; do
    run cat tests/run/$t.py
    run ./minipy tests/run/$t.py
    run "python3 - < tests/run/$t.py 2>&1 | tail -1"
done

F=$OUT/print.txt
run ./minipy ex/bindprint.py
run ./minipy ex/delprint.py
run "python3 - < ex/delprint.py 2>&1 | tail -1"

F=$OUT/heapdel.txt
run "./minipy --trace-heap examples/names.py | python3 -c 'import json, sys; [print(f[\"caption\"]) for f in json.load(sys.stdin)[\"frames\"] if f[\"caption\"].startswith(\"Line 5\")]'"

F=$OUT/tests.txt
run "make -s test; make -s check | tail -1; make -s compare-run | tail -1"
run "ls tests/run/*.py | wc -l"
run "make -s sweep"
run "make -s fuzz-dict"
run "make -s fuzz-eval"

F=$OUT/ex1.txt
run ./minipy ex/ex1.py
run "python3 - < ex/ex1.py 2>&1 | tail -1"
F=$OUT/ex2.txt
run "./minipy --trace-names ex/ex2.py | python3 cpy/slots.py"
run python3 ex/ex2cpy.py
F=$OUT/ex3.txt
run "./minipy --trace-names ex/ex3.py | python3 -c 'import json, sys; print(json.load(sys.stdin)[\"frames\"][5][\"caption\"])'"
run python3 cpy/module_table.py
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson12/gen.py" "$WORK" "$CPYTHON" "$OUT" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

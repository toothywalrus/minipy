#!/bin/sh
# Records every output lesson 11 of the course ("Dicts: a hash table that
# keeps order") shows, from minipy at a tag and the python3 on PATH
# (CPython 3.15.2, 64-bit, default build).
#
#   sh tools/record_lesson11.sh OUTDIR [REF]      REF defaults to lesson-11.1
#
# Builds REF in a temporary directory, copies tools/lesson11/ex and cpy
# into it, writes ex/ex2.py with the command the lesson shows, and runs
# there each command the lesson shows. OUTDIR gets one transcript per
# block ("$ command", then its stdout and stderr) and trace.json, the
# figure. The CPython scripts read dict internals with ctypes at the
# offsets of a 64-bit default build.
set -e
[ -n "$1" ] || { echo "usage: sh $0 OUTDIR [REF]" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-11.1}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l11.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/trace.json
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
cd "$WORK"
make -s minipy
cp -R "$HERE/lesson11/ex" "$HERE/lesson11/cpy" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

F=$OUT/ex2gen.txt
run "python3 -c 'print(\"d = {}\"); print(\"d[0] = 0\\ndel d[0]\\n\" * 100, end=\"\"); print(\"print(d, len(d))\")' > ex/ex2.py"
run "wc -l < ex/ex2.py"

F=$OUT/example.txt
run ./minipy examples/dicts.py
run python3 examples/dicts.py

./minipy --trace-dict examples/dicts.py > "$OUT/trace.json"

F=$OUT/table.txt;   run python3 cpy/table.py
F=$OUT/sizes.txt;   run python3 cpy/sizes.py
F=$OUT/structs.txt
run "python3 -c 'import sys; print(sys.getsizeof({}), sys.getsizeof({5: \"five\"}), sys.getsizeof({\"a\": 1}))'"

F=$OUT/errors.txt
run ./minipy tests/run/err-dict-key.py
run "python3 - < tests/run/err-dict-key.py 2>&1 | tail -1"
run ./minipy tests/run/err-dict-unhashable.py
run "python3 - < tests/run/err-dict-unhashable.py 2>&1 | tail -1"
run ./minipy tests/run/err-del-name.py

F=$OUT/display.txt
run "python3 -m dis cpy/display.py"

F=$OUT/tests.txt
run "make -s test; make -s check | tail -1; make -s compare-run | tail -1"
run "ls tests/run/*.py | wc -l"
run "make -s sweep"
run make -s fuzz-dict

# The check of the check: growth at used * 2 instead of used * 3.
F=$OUT/mutant.txt
mkdir mutant
git -C "$REPO" archive "$REF" | tar -x -C mutant
sed -i '' 's/log2_keysize(d->used \* 3)/log2_keysize(d->used * 2)/' mutant/src/dictobject.c
grep -c 'log2_keysize(d->used \* 2)' mutant/src/dictobject.c >> "$F"
(cd mutant && make -s minipy && echo '$ python3 tests/fuzz-dict.py ./minipy 1 400 | tail -1' &&
    python3 tests/fuzz-dict.py ./minipy 1 400 | tail -1) >> "$F" 2>&1 || true

F=$OUT/ex1.txt
run "./minipy --trace-dict ex/ex1.py | python3 -c 'import json, sys; print(json.load(sys.stdin)[\"frames\"][-1][\"caption\"])'"
run python3 cpy/ex1table.py
F=$OUT/ex2.txt
run "./minipy ex/ex2.py"
run "./minipy --trace-dict ex/ex2.py | grep -c 'is rebuilt'"
run python3 ex/ex2cpy.py
F=$OUT/ex3.txt
run "./minipy ex/ex3.py"
run "python3 ex/ex3.py"
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

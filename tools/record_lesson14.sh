#!/bin/sh
# Records every output lesson 14 of the course ("Finding reference counting
# bugs") shows, from minipy at a tag, the python3 on PATH (CPython 3.15.2,
# 64-bit, default build) and a debug build of CPython 3.15.2.
#
#   PYDEBUG=/path/to/python.exe sh tools/record_lesson14.sh OUTDIR [REF]
#
# PYDEBUG is the python.exe of a CPython v3.15.2 tree configured
# --with-pydebug; the commands run it as python3.15d, the name its
# `make install` would give it. REF defaults to lesson-14. Builds REF in a
# temporary directory, copies tools/lesson14/ex and cpy into it, and runs
# there each command the lesson shows. OUTDIR gets one transcript per block
# ("$ command", then its stdout and stderr). AddressSanitizer's reports
# name source files without their directories, so no path of the machine
# shows in them; they do show addresses and a process id, which change
# from run to run. With CPYTHON set to a CPython v3.15.2 checkout, it also
# writes OUTDIR/index.md from tools/lesson14/lesson.tmpl (gen.py).
set -e
[ -n "$1" ] || { echo "usage: PYDEBUG=... sh $0 OUTDIR [REF]" >&2; exit 2; }
[ -x "$PYDEBUG" ] || { echo "$0: set PYDEBUG to a --with-pydebug python.exe" >&2; exit 2; }
mkdir -p "$1"
OUT=$(cd "$1" && pwd)
REF=${2:-lesson-14}
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/minipy-l14.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
rm -f "$OUT"/*.txt "$OUT"/index.md
git -C "$REPO" archive "$REF" | tar -x -C "$WORK"
cd "$WORK"
mkdir bin
ln -s "$PYDEBUG" bin/python3.15d
PATH=$WORK/bin:$PATH
make -s minipy minipy-debug refbugs
cp -R "$HERE/lesson14/ex" "$HERE/lesson14/cpy" .

run() {  # run CMD: append "$ CMD" and its stdout and stderr to $F
    printf '$ %s\n' "$*" >> "$F"
    sh -c "$*" >> "$F" 2>&1 || true
}

F=$OUT/leak.txt;      run tests/refbugs/leak-debug
F=$OUT/leak-asan.txt; run tests/refbugs/leak-asan
F=$OUT/leak-lsan.txt; run 'ASAN_OPTIONS=detect_leaks=1 tests/refbugs/leak-asan; echo "exit status $?"'
F=$OUT/clean.txt;     run ./minipy-debug --refs examples/refs.py
F=$OUT/uaf.txt;       run "tests/refbugs/uaf-asan 2>&1 | sed -n '1,25p'"
F=$OUT/uaf-debug.txt; run tests/refbugs/uaf-debug

F=$OUT/total.txt
run "python3 -c 'import sys; print(hasattr(sys, \"gettotalrefcount\"))'"
run "python3.15d -c 'import sys; print(hasattr(sys, \"gettotalrefcount\"), hasattr(sys, \"getobjects\"))'"
F=$OUT/showrefcount.txt
run "python3.15d -c 'import sys; print(sys._is_immortal(300), sys._is_immortal(1025))'"
run "python3.15d -X showrefcount -c 'xs = [1025]'"
for e in "[]" "[300]" "[1025]" "[1025, 1026]"; do
    run "python3.15d -X showrefcount cpy/leak.py '$e'"
done
F=$OUT/hunt.txt; run python3.15d cpy/hunt.py
# Read from stdin, so that the fatal error names <stdin>, not the path
F=$OUT/uaf-py.txt; run 'python3.15d - < cpy/uaf.py; echo "exit status $?"'

F=$OUT/tests.txt
run "make -s test; make -s check | tail -4; make -s compare-run | tail -1"
run "ls tests/run/*.py | wc -l"
run "make -s sweep"

# The exercises' C files are built the way tests/refbugs' are.
cp ex/ex1.c ex/ex3.c tests/refbugs/
F=$OUT/ex1.txt
run make -s tests/refbugs/ex1-debug
run 'tests/refbugs/ex1-debug; echo "exit status $?"'
run python3 cpy/none.py
F=$OUT/ex2.txt; run ./minipy-debug --refs ex/ex2.py
F=$OUT/ex3.txt
run make -s tests/refbugs/ex3-debug tests/refbugs/ex3-asan
run tests/refbugs/ex3-debug
run tests/refbugs/ex3-asan
if [ -n "$CPYTHON" ]; then
    python3 "$HERE/lesson14/gen.py" "$WORK" "$CPYTHON" "$OUT" "$REF" > "$OUT/index.md"
fi
echo "recorded $REF ($(git -C "$REPO" rev-parse --short "$REF")) into $OUT"

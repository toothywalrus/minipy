#!/bin/sh
# The tests: run minipy on every tests/cases/NAME.py and compare with the
# expected files beside it.
#
#   NAME.out   expected stdout of `minipy --tokens NAME.py`
#   NAME.err   expected stderr; when it exists minipy must exit with 1,
#              otherwise with 0 and print nothing on stderr
#
# and `minipy --trace` on every examples/NAME.py against tests/traces/NAME.json.
#
#   sh tests/run.sh ./minipy
MINIPY=${1:-./minipy}
tmp=$(mktemp -d)
trap 'rm -r "$tmp"' EXIT
pass=0
fail=0

check() {   # name, what, expected file, actual file
    if cmp -s "$3" "$4"; then
        return 0
    fi
    echo "FAIL $1: $2 differs"
    diff "$3" "$4" | head -20
    return 1
}

for f in tests/cases/*.py; do
    base=${f%.py}
    "$MINIPY" --tokens "$f" > "$tmp/out" 2> "$tmp/err"
    status=$?
    ok=1
    check "$f" stdout "$base.out" "$tmp/out" || ok=0
    if [ -f "$base.err" ]; then
        check "$f" stderr "$base.err" "$tmp/err" || ok=0
        [ "$status" -eq 1 ] || { echo "FAIL $f: exit status $status, expected 1"; ok=0; }
    else
        check "$f" stderr /dev/null "$tmp/err" || ok=0
        [ "$status" -eq 0 ] || { echo "FAIL $f: exit status $status, expected 0"; ok=0; }
    fi
    if [ "$ok" -eq 1 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); fi
done

for f in examples/*.py; do
    name=$(basename "$f" .py)
    "$MINIPY" --trace "$f" > "$tmp/trace" 2> /dev/null
    if check "$f" trace "tests/traces/$name.json" "$tmp/trace"; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
    fi
done

echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]

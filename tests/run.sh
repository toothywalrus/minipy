#!/bin/sh
# The tests: run minipy on every tests/cases/NAME.py and compare with the
# expected files beside it.
#
#   NAME.out   expected stdout of `minipy --tokens NAME.py`
#   NAME.err   expected stderr; when it exists minipy must exit with 1,
#              otherwise with 0 and print nothing on stderr
#
# Then tests/parse/NAME.py the same way with `minipy --ast`:
#
#   NAME.ast   expected stdout of `minipy --ast NAME.py`
#   NAME.err   as above
#
# Then tests/run/NAME.py the same way, running the program (`minipy NAME.py`):
#
#   NAME.out   expected stdout
#   NAME.err   as above
#
# Then the traces: tests/traces/NAME.json is the expected output of
# `minipy --trace examples/NAME.py`, tests/traces/NAME.expr.json that of
# `minipy --trace-expr examples/NAME.py`, NAME.stmt.json that of
# `minipy --trace-stmt examples/NAME.py`, NAME.decide.json that of
# `minipy --trace-decide examples/NAME.py`, and NAME.eval.json that of
# `minipy --trace-eval examples/NAME.py`.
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

run_cases() {   # mode (may be empty), directory, extension of the expected stdout
    for f in "$2"/*.py; do
        base=${f%.py}
        "$MINIPY" $1 "$f" > "$tmp/out" 2> "$tmp/err"
        status=$?
        ok=1
        check "$f" stdout "$base.$3" "$tmp/out" || ok=0
        if [ -f "$base.err" ]; then
            check "$f" stderr "$base.err" "$tmp/err" || ok=0
            [ "$status" -eq 1 ] || { echo "FAIL $f: exit status $status, expected 1"; ok=0; }
        else
            check "$f" stderr /dev/null "$tmp/err" || ok=0
            [ "$status" -eq 0 ] || { echo "FAIL $f: exit status $status, expected 0"; ok=0; }
        fi
        if [ "$ok" -eq 1 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); fi
    done
}

run_cases --tokens tests/cases out
run_cases --ast tests/parse ast
run_cases "" tests/run out

for t in tests/traces/*.json; do
    name=$(basename "$t" .json)
    case $name in
        *.expr) mode=--trace-expr; name=${name%.expr} ;;
        *.stmt) mode=--trace-stmt; name=${name%.stmt} ;;
        *.decide) mode=--trace-decide; name=${name%.decide} ;;
        *.eval) mode=--trace-eval; name=${name%.eval} ;;
        *) mode=--trace ;;
    esac
    "$MINIPY" "$mode" "examples/$name.py" > "$tmp/trace" 2> /dev/null
    if check "examples/$name.py" "$mode" "$t" "$tmp/trace"; then
        pass=$((pass + 1))
    else
        fail=$((fail + 1))
    fi
done

echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]

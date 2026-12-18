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
# then tests/asm/NAME.asm the same way with `minipy --asm`:
#
#   NAME.out   the expected listing
#   NAME.err   as above
#
# tests/dis/NAME.py with `minipy --dis` (NAME.out) and tests/run-asm/NAME.asm
# with `minipy --run-asm` (NAME.out, NAME.err), and each
# tests/run/NAME.py again with `minipy --refs NAME.py`, whose last line must
# say that no object is left alive and that every static object is back to
# its starting reference count, whether the program ended normally or not.
# The debug build (minipy-debug) also prints the total of references held,
# which must be 0.
#
# Then tests/cycles/NAME.py, programs that make reference cycles, with
# `minipy --refs NAME.py`:
#
#   NAME.out   expected stdout
#   NAME.refs  expected last line of stderr, the --refs report: since the
#              collection at the end frees the cycles, no object alive
#
# Then the traces: tests/traces/NAME.json is the expected output of
# `minipy --trace examples/NAME.py`, tests/traces/NAME.expr.json that of
# `minipy --trace-expr examples/NAME.py`, NAME.stmt.json that of
# `minipy --trace-stmt examples/NAME.py`, NAME.decide.json that of
# `minipy --trace-decide examples/NAME.py`, NAME.eval.json that of
# `minipy --trace-eval examples/NAME.py`, NAME.heap.json that of
# `minipy --trace-heap examples/NAME.py`, NAME.ops.json that of
# `minipy --trace-ops examples/NAME.py`, NAME.int.json that of
# `minipy --trace-int examples/NAME.py`, NAME.str.json that of
# `minipy --trace-str examples/NAME.py`, NAME.list.json that of
# `minipy --trace-list examples/NAME.py`, NAME.dict.json that of
# `minipy --trace-dict examples/NAME.py`, NAME.names.json that of
# `minipy --trace-names examples/NAME.py`, NAME.gc.json that of
# `minipy --trace-gc examples/NAME.py`, NAME.collect.json that of
# `minipy --trace-collect examples/NAME.py`, NAME.gens.json that of
# `minipy --trace-gens examples/NAME.py`, and NAME.pool.json that of
# `minipy --trace-pool examples/NAME.py`.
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

run_cases() {   # mode (may be empty), directory, extension of the expected
                # stdout, extension of the programs (py if not given)
    for f in "$2"/*."${4:-py}"; do
        base=${f%.*}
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
run_cases --asm tests/asm out asm
run_cases --dis tests/dis out
run_cases --run-asm tests/run-asm out asm

for f in tests/run/*.py; do
    "$MINIPY" --refs "$f" > /dev/null 2> "$tmp/err"
    last=$(tail -n 1 "$tmp/err")
    total=$(grep '^\[refs\] total references: ' "$tmp/err")
    if [ -n "$total" ] && [ "$total" != "[refs] total references: 0" ]; then
        last="$total"
    fi
    case $last in
        "[refs] 0 objects alive: "*"; static objects back to their starting counts")
            pass=$((pass + 1)) ;;
        *)
            echo "FAIL $f: --refs says: $last"
            fail=$((fail + 1)) ;;
    esac
done

for f in tests/cycles/*.py; do
    base=${f%.py}
    "$MINIPY" --refs "$f" > "$tmp/out" 2> "$tmp/err"
    status=$?
    tail -n 1 "$tmp/err" > "$tmp/last"
    ok=1
    check "$f" stdout "$base.out" "$tmp/out" || ok=0
    check "$f" "--refs report" "$base.refs" "$tmp/last" || ok=0
    [ "$status" -eq 0 ] || { echo "FAIL $f: exit status $status, expected 0"; ok=0; }
    if [ "$ok" -eq 1 ]; then pass=$((pass + 1)); else fail=$((fail + 1)); fi
done

for t in tests/traces/*.json; do
    name=$(basename "$t" .json)
    case $name in
        *.expr) mode=--trace-expr; name=${name%.expr} ;;
        *.stmt) mode=--trace-stmt; name=${name%.stmt} ;;
        *.decide) mode=--trace-decide; name=${name%.decide} ;;
        *.eval) mode=--trace-eval; name=${name%.eval} ;;
        *.heap) mode=--trace-heap; name=${name%.heap} ;;
        *.ops) mode=--trace-ops; name=${name%.ops} ;;
        *.int) mode=--trace-int; name=${name%.int} ;;
        *.str) mode=--trace-str; name=${name%.str} ;;
        *.list) mode=--trace-list; name=${name%.list} ;;
        *.dict) mode=--trace-dict; name=${name%.dict} ;;
        *.names) mode=--trace-names; name=${name%.names} ;;
        *.gc) mode=--trace-gc; name=${name%.gc} ;;
        *.collect) mode=--trace-collect; name=${name%.collect} ;;
        *.gens) mode=--trace-gens; name=${name%.gens} ;;
        *.vm) mode=--trace-vm; name=${name%.vm} ;;
        *.compile) mode=--trace-compile; name=${name%.compile} ;;
        *.pool)
            # The trace is the release build's, with the pools: the debug
            # build's objects carry three more header fields and land in
            # other size classes, and MINIPY_MALLOC=malloc has no pools.
            case $MINIPY in *-debug) continue ;; esac
            [ "$MINIPY_MALLOC" = malloc ] && continue
            mode=--trace-pool; name=${name%.pool} ;;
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

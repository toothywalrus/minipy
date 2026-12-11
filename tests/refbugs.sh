#!/bin/sh
# The planted bugs of tests/refbugs (make refbugs builds them), and what
# each tool must say about them:
#
#   leak-debug   (REF_DEBUG) prints leak-debug.out: the total of references
#                held, 3, and the three ints left alive
#   leak-asan    (AddressSanitizer) prints leak-asan.out: the plain counts,
#                and nothing from ASan, which looks for no leaks on macOS
#   uaf-asan     with MINIPY_MALLOC=malloc, stops with ASan's
#                heap-use-after-free report, its read in decref() called
#                from dict_dealloc(), the free in int_dealloc(); with the
#                pools, with a use-after-poison report of the same read, the
#                freed block being poisoned by obmalloc.c, with no free to
#                show
#
#   sh tests/refbugs.sh
tmp=$(mktemp -d)
trap 'rm -r "$tmp"' EXIT
pass=0
fail=0
ok() { pass=$((pass + 1)); }
bad() { echo "FAIL $1"; fail=$((fail + 1)); }

for b in leak-debug leak-asan; do
    tests/refbugs/$b > "$tmp/out" 2> "$tmp/err"
    if [ $? -eq 0 ] && cmp -s "$tmp/out" tests/refbugs/$b.out && [ ! -s "$tmp/err" ]; then
        ok
    else
        bad "$b: output differs from tests/refbugs/$b.out"
        diff tests/refbugs/$b.out "$tmp/out" | head -10
    fi
done

# abort_on_error=0: exit with status 1, not abort(), which the shell reports
ASAN_OPTIONS=abort_on_error=0 MINIPY_MALLOC=malloc tests/refbugs/uaf-asan > "$tmp/out" 2> "$tmp/err"
status=$?
if [ "$status" -ne 0 ] &&
   grep -q "ERROR: AddressSanitizer: heap-use-after-free" "$tmp/err" &&
   sed -n '/^READ/,/^$/p' "$tmp/err" | grep -q " in dict_dealloc " &&
   sed -n '/^freed by/,/^$/p' "$tmp/err" | grep -q " in int_dealloc "; then
    ok
else
    bad "uaf-asan (malloc): exit status $status, and no use-after-free report of the expected shape"
    head -12 "$tmp/err"
fi

ASAN_OPTIONS=abort_on_error=0 tests/refbugs/uaf-asan > "$tmp/out" 2> "$tmp/err"
status=$?
if [ "$status" -ne 0 ] &&
   grep -q "ERROR: AddressSanitizer: use-after-poison" "$tmp/err" &&
   sed -n '/^READ/,/^$/p' "$tmp/err" | grep -q " in dict_dealloc "; then
    ok
else
    bad "uaf-asan (pools): exit status $status, and no use-after-poison report of the expected shape"
    head -12 "$tmp/err"
fi

echo "$pass passed, $fail failed"
[ "$fail" -eq 0 ]

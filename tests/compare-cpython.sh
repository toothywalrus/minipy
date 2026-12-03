#!/bin/sh
# Compare minipy's tokens with CPython's, for every tests/cases/*.py.
#
#   sh tests/compare-cpython.sh ./minipy
#
# CPython side: `python3 -m tokenize -e`, minus the ENCODING, COMMENT and NL
# tokens, which tokenize adds for tools and the parser never sees. For a file
# minipy rejects, the script also shows what CPython's compile() says.
# Needs python3 on PATH; written against CPython 3.15.2.
MINIPY=${1:-./minipy}
tmp=$(mktemp -d)
trap 'rm -r "$tmp"' EXIT

python3 --version
for f in tests/cases/*.py; do
    "$MINIPY" --tokens "$f" > "$tmp/mini.out" 2> "$tmp/mini.err"
    status=$?
    python3 -m tokenize -e "$f" > "$tmp/cpy.all" 2> "$tmp/cpy.err"
    awk '$2 != "ENCODING" && $2 != "COMMENT" && $2 != "NL"' "$tmp/cpy.all" > "$tmp/cpy.out"
    if [ "$status" -eq 0 ]; then
        if cmp -s "$tmp/mini.out" "$tmp/cpy.out"; then
            echo "same    $f"
        else
            echo "DIFFERS $f"
            diff "$tmp/cpy.out" "$tmp/mini.out" | sed 's/^/        /'
        fi
    else
        # python3 -m tokenize prints nothing when it fails, so list the tokens
        # CPython produced before its error the same way, one at a time.
        python3 -c '
import sys, tokenize
try:
    for t in tokenize.tokenize(open(sys.argv[1], "rb").readline):
        if t.type in (tokenize.ENCODING, tokenize.COMMENT, tokenize.NL):
            continue
        pos = f"{t.start[0]},{t.start[1]}-{t.end[0]},{t.end[1]}:"
        print(f"{pos:<20}{tokenize.tok_name[t.exact_type]:<15}{t.string!r:<15}")
except (SyntaxError, tokenize.TokenError):
    pass
' "$f" > "$tmp/cpy.stream"
        n=$(($(wc -l < "$tmp/mini.out")))
        if [ "$n" -gt 0 ]; then head -n "$n" "$tmp/cpy.stream"; fi > "$tmp/cpy.head"
        if cmp -s "$tmp/mini.out" "$tmp/cpy.head"; then
            echo "error   $f (tokens before the error: $n, the same)"
        else
            echo "error   $f (tokens before the error differ)"
            diff "$tmp/cpy.head" "$tmp/mini.out" | sed 's/^/        /'
        fi
        sed 's/^/        minipy:   /' "$tmp/mini.err"
        if [ -s "$tmp/cpy.err" ]; then
            sed 's/^/        tokenize: /' "$tmp/cpy.err"
        else
            echo "        tokenize: no error"
        fi
        python3 -c '
import sys
path = sys.argv[1]
try:
    compile(open(path, "rb").read(), path, "exec")
    print("no error")
except SyntaxError as e:
    print(f"{path}:{e.lineno}:{e.offset}: {type(e).__name__}: {e.msg}")
' "$f" | sed 's/^/        compile:  /'
    fi
done

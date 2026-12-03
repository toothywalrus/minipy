# minipy

An interpreter for a subset of Python, written in C11, built one piece at a
time alongside the course "Building a Python in C" at
<https://blog.toothywalrus.dev/lib/python-in-c/>. Each lesson's code is a tag:
`lesson-01`, `lesson-02`, and so on. A fix to an old lesson gets a new tag
(`lesson-01.1`); tags never move.

At `lesson-01` minipy has only a tokenizer.

## Build and test

```sh
make            # builds ./minipy; any C11 compiler, warnings are errors
make test       # runs tests/run.sh
make check      # the tests again, under AddressSanitizer and UBSan
make compare    # minipy's tokens against CPython's; needs python3 on PATH
```

## Use

```sh
./minipy --tokens examples/indent.py    # one token per line
./minipy --trace examples/indent.py     # the tokenizer's steps as JSON
```

`--tokens` prints in the format of `python3 -m tokenize -e`, so the two can
be diffed. minipy prints only the tokens a parser receives: no `ENCODING`,
`COMMENT` or `NL`.

`--trace` writes one JSON frame per tokenizer step (a line measured, a token
emitted, a blank line skipped, a newline inside brackets skipped), in the
shape the course's step-through figures read.

## What the tokenizer accepts

Names (ASCII), decimal integers and floats, single-line strings in `'` or
`"`, every operator in CPython's `Grammar/Tokens` except `!`, comments, blank
lines, indentation with spaces, and newlines inside brackets. It rejects,
with an error, what it does not support: tabs in indentation, backslash
continuation, triple-quoted strings, string prefixes (`f`, `r`, `b`, ...),
hexadecimal/octal/binary literals, underscores in numbers, imaginary
literals, non-ASCII names.

Errors are printed as `FILE:LINE:COLUMN: error: MESSAGE`, with the column
counted from 1, and minipy exits with status 1.

## Tests

`tests/cases/NAME.py` is an input; `NAME.out` is the expected output of
`minipy --tokens`, and `NAME.err`, when present, the expected error.
`tests/traces/NAME.json` is the expected `--trace` output for
`examples/NAME.py`. The expected files were recorded from minipy and checked
against CPython 3.15.2 with `make compare`: every file minipy accepts gives
the same tokens as CPython except `non-ascii-string.py`, where minipy counts
columns in bytes and CPython in characters.

`make traces` rewrites the expected traces after a change; review the diff.

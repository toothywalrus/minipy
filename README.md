# minipy

An interpreter for a subset of Python, written in C11, built one piece at a
time alongside the course "Building a Python in C" at
<https://blog.toothywalrus.dev/lib/python-in-c/>. Each lesson's code is a tag:
`lesson-01`, `lesson-02`, and so on. A fix to an old lesson gets a new tag
(`lesson-01.1`); tags never move.

At `lesson-04` minipy has a tokenizer and a parser: a file of statements
(assignments, `if`, `while`, `def`, `return`) becomes a syntax tree. The
parser reads each token once and never goes back; `--decisions` shows the
choices it makes and what each one looked at.

## Build and test

```sh
make            # builds ./minipy with -std=c11, warnings are errors
make test       # runs tests/run.sh
make check      # the tests again, under AddressSanitizer and UBSan
make compare    # minipy's tokens against CPython's; needs python3 on PATH
make compare-ast  # minipy's syntax trees against CPython's ast.dump()
make fuzz       # random snippets through both tokenizers; needs python3 too
make fuzz-ast   # random expressions, programs and soup through both parsers
make expected   # rewrite tests/parse/*.ast and tests/traces/; review the diff
```

The code is C11 plus a GCC/Clang format attribute that other compilers
skip. It has been built and tested with Apple clang 21.0.0 on macOS only.

## Use

```sh
./minipy --tokens examples/indent.py          # one token per line
./minipy --trace examples/indent.py           # the tokenizer's steps as JSON
./minipy --ast examples/precedence.py         # the syntax tree
./minipy --ast-attrs examples/precedence.py   # the same, with positions
./minipy --trace-expr examples/precedence.py  # the expression parser's steps
./minipy --trace-stmt examples/countdown.py   # the statement parser's steps
./minipy --decisions examples/assign.py       # the parser's choices
./minipy --trace-decide examples/assign.py    # the same, as JSON
```

`--tokens` prints in the format of `python3 -m tokenize -e`, so the two can
be diffed. minipy prints only the tokens a parser receives: no `ENCODING`,
`COMMENT` or `NL`.

`--trace` writes one JSON frame per tokenizer step (a line measured, a token
emitted, a blank line skipped, a newline inside brackets skipped), in the
shape the course's step-through figures read.

`--ast` prints the tree as Python 3.15's `ast.dump(tree, indent=2)` does, and
`--ast-attrs` as `ast.dump(tree, indent=2, include_attributes=True)`, so the
two can be diffed. `--trace-expr` writes one frame per step of the
precedence-climbing loop: an operand read, an operator taken or left, a
node built. `--trace-stmt` writes one frame per step of the statement
parser: a statement function called, a NEWLINE, INDENT or DEDENT consumed,
a statement built. `--decisions` prints one line for each choice the parser
makes about what comes next (in `statement()`, `simple_stmt()`, `atom()`,
`primary()` and `arguments()`): the token it was at, the tokens it looked
at, and what it chose. `--trace-decide` writes the same as JSON frames.

## What the parser accepts

Statements: expressions, assignments (`a = b = 1`, with names,
attributes, subscripts, tuples and lists as targets), augmented
assignments (`n += 1`), `pass`, `break`, `continue`, `return`, `if` with
`elif` and `else`, `while` with `else`, and `def` with positional
parameters and default values. A chain of `elif` clauses may have at most
1,000 of them; CPython has no fixed limit. Several simple statements may share a line
with `;`, and a block may be on the header's line (`if x: y = 1`). It
rejects, with "... not supported": `for`, `with`, `try`, `class`, `async`,
`del`, `global`, `nonlocal`, `import`, `raise`, `assert`, decorators,
annotations, and `*`, `**` and `/` in parameters.

Expressions:
names, numbers, strings (adjacent ones joined), `True`, `False`, `None`,
`...`, tuples, lists, dicts, sets, calls with positional and keyword
arguments, attributes, subscripts and slices, the unary operators `- + ~`,
every binary operator, comparisons (chained), `not`, `and`, `or`, and
`x if c else y`. It rejects, with "... not supported": `lambda`, `await`,
`yield`, `*` and `**` unpacking, comprehensions, `:=` and `\N{...}`
escapes.

Syntax errors are reported where CPython reports its generic "invalid
syntax": at the furthest token read. Some of the specific messages of
CPython's second pass are reproduced ("expected ':'", "expected an
indented block after 'if' statement on line 1", "cannot assign to function
call"); others, like "Perhaps you forgot a comma?" and the "Maybe you meant
'=='" that CPython adds to some assignment errors, are not.

## What the tokenizer accepts

Names (ASCII), decimal integers and floats, single-line strings in `'` or
`"`, every operator in CPython's `Grammar/Tokens` except `!`, comments, blank
lines, indentation with spaces, and newlines inside brackets. It rejects,
with an error, what it does not support: tabs in indentation, backslash
continuation, triple-quoted strings, string prefixes (`f`, `r`, `b`, ...),
hexadecimal/octal/binary literals, underscores in numbers, imaginary
literals, non-ASCII names.

minipy reads `\r\n` line endings as `\n`. CPython keeps them: its
`NEWLINE` token's text is `'\r\n'`, one column wider.

Errors are printed as `FILE:LINE:COLUMN: error: MESSAGE`, with the column
counted from 1, and minipy exits with status 1.

## Tests

`tests/cases/NAME.py` is an input; `NAME.out` is the expected output of
`minipy --tokens`, and `NAME.err`, when present, the expected error.
`tests/traces/NAME.json` is the expected `--trace` output for
`examples/NAME.py`, `NAME.expr.json` the expected `--trace-expr` output,
`NAME.stmt.json` the expected `--trace-stmt` output and `NAME.decide.json`
the expected `--trace-decide` output. The expected
files were recorded from minipy and checked
against CPython 3.15.2 with `make compare`: every file minipy accepts gives
the same tokens as CPython except `non-ascii-string.py`, where minipy counts
columns in bytes and CPython in characters, and `crlf.py`, for the line
endings. `make fuzz` checks 12,000 random snippets the same way.

`tests/parse/NAME.py` is a parser input, `NAME.ast` the expected output of
`minipy --ast` and `NAME.err` the expected error. `make compare-ast` checks
every input both accept against `ast.dump()`, positions included, and lists
the errors side by side; `make fuzz-ast` does the same for 3,000 random
expressions, 3,000 random programs, and 6,000 random token sequences and
lines.

`make expected` rewrites the expected parser outputs and traces after a
change; review the diff.

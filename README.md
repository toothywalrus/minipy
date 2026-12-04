# minipy

An interpreter for a subset of Python, written in C11, built one piece at a
time alongside the course "Building a Python in C" at
<https://blog.toothywalrus.dev/lib/python-in-c/>. Each lesson's code is a tag:
`lesson-01`, `lesson-02`, and so on. A fix to an old lesson gets a new tag
(`lesson-01.1`); tags never move.

At `lesson-05` minipy runs programs. A tokenizer and a parser turn a file
of statements into a syntax tree, and a tree-walking evaluator runs it,
with 64-bit C integers as the only values: enough for loops, conditions
and `print()`.

## Build and test

```sh
make            # builds ./minipy with -std=c11, warnings are errors
make test       # runs tests/run.sh
make check      # the tests again, under AddressSanitizer and UBSan
make compare    # minipy's tokens against CPython's; needs python3 on PATH
make compare-ast  # minipy's syntax trees against CPython's ast.dump()
make fuzz       # random snippets through both tokenizers; needs python3 too
make fuzz-ast   # random expressions, programs and soup through both parsers
make compare-run  # every tests/run program through minipy and CPython
make fuzz-eval  # random integer expressions through both evaluators
make expected   # rewrite tests/parse, tests/run and tests/traces; review the diff
```

The code is C11 plus a GCC/Clang format attribute that other compilers
skip. It has been built and tested with Apple clang 21.0.0 on macOS only.

## Use

```sh
./minipy examples/squares.py                  # run a program
./minipy --trace-eval examples/squares.py     # the evaluator's steps as JSON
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

## What the evaluator runs

`minipy FILE.py` parses the file, checks that the evaluator can run all of
it, and runs it. The check comes first, so a program that uses something
the evaluator does not run yet prints nothing: like CPython, which
compiles the whole file before running any of it.

Values are C `int64_t`. `True` and `False` are 1 and 0, and so are the
results of comparisons and `not`, so `print(2 > 1)` prints `1` where
Python prints `True`. `and`, `or` and `x if c else y` work as in Python
and return one of their operands. `//` and `%` round down, as Python's
do, not toward zero as C's do; `>>` of a negative number rounds down too.

Statements: expression statements, `print(...)` with positional
arguments, assignment to names (`a = b = 1`), augmented assignment to a
name, `if`/`elif`/`else`, `while`/`else`, `break`, `continue` and `pass`.
Variables are global; there are no functions yet.

Errors while running stop the program with
`FILE:LINE:COLUMN: error: NAME: MESSAGE`, after the output printed so far:

- `NameError: name 'x' is not defined`, `ZeroDivisionError: division by
  zero`, `ZeroDivisionError: zero to a negative power` and `ValueError:
  negative shift count`, with CPython's messages;
- `OverflowError: result does not fit in 64 bits` when a result, or the
  value of any part of an expression, is outside the 64-bit range. CPython
  does not raise it there: its ints grow as large as a result needs.
  minipy checks before each operation, since signed overflow is undefined
  behaviour in C;
- `a negative power is not supported yet: it makes a float`, for `2 ** -1`.

Refused before running, with an error: `def` and calls other than
`print()`, `return`, strings, floats, `None`, `...`, displays, attributes,
subscripts, `/` (it makes a float), `@`, `is` and `in`, assignment to
anything but a name, using the value of `print()`, int literals that do
not fit in 64 bits, and `break`, `continue` or `return` outside a loop or
function, with CPython's messages for those three.

`--trace-eval` writes one JSON frame per step of the evaluator: a
statement started, an expression's value computed, a variable stored, a
line printed, a branch taken.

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
`NAME.stmt.json` the expected `--trace-stmt` output, `NAME.decide.json`
the expected `--trace-decide` output and `NAME.eval.json` the expected
`--trace-eval` output. The expected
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

`tests/run/NAME.py` is a program, `NAME.out` its expected output and
`NAME.err` its expected error. `make compare-run` runs each one with
CPython too and lists the differences; the ones minipy makes on purpose
(64-bit ints, no bools, no floats, strings or functions yet) are listed
with their reason in `tests/compare-run.py`. `make fuzz-eval` runs 3,000
random integer expressions through minipy and checks each against
CPython's value or exception, or, where minipy must stop with an error of
its own, that it does.

`make check` builds with AddressSanitizer and UBSan, with UBSan set to stop
the program at the first undefined behaviour, and runs the tests again.
Apple clang's AddressSanitizer does not support leak detection on macOS.

`make expected` rewrites the expected parser outputs, program outputs and
traces after a change; review the diff.

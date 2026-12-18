# minipy

An interpreter for a subset of Python, written in C11, built one piece at a
time alongside the course "Building a Python in C" at
<https://blog.toothywalrus.dev/lib/python-in-c/>. Each lesson's code is a tag:
`lesson-01`, `lesson-02`, and so on. A fix to an old lesson gets a new tag
(`lesson-01.1`); tags never move.

At `lesson-22` minipy runs programs. A tokenizer and a parser turn a file
of statements into a syntax tree, a compiler turns the tree into bytecode,
and an evaluation loop runs that on a stack of values. (The tree-walking
evaluator of the earlier lessons is still there, for their traces and to
compare with: `minipy --walk`.)
Every value is an object with a reference count and a type pointer: ints
of any size, floats, strs, lists, tuples, dicts, `True` and `False`, `None`, `NotImplemented`,
and the types themselves. Operators, comparisons and truth are found in slots on
the operands' types, and the variables are entries in a dict. Reference
counts free objects as soon as nothing refers to them, and a cycle
collector frees the rings of lists, tuples and dicts that only refer to
each other. Some objects are made once and shared: the ints from -5 to
1024, interned strs, and the static objects, which are immortal. The
objects' memory comes from a small-object allocator after CPython's
pymalloc: arenas, cut into pools, cut into blocks of one size each.

## Build and test

```sh
make            # builds ./minipy with -std=c11, warnings are errors
make test       # runs tests/run.sh
make check      # the tests again, under AddressSanitizer and UBSan (with the
                #   pools, then with MINIPY_MALLOC=malloc), and with the debug
                #   build; then the planted bugs of tests/refbugs and the
                #   allocator's own test
make minipy-debug  # the debug build: a total of references, a list of live objects
make compare    # minipy's tokens against CPython's; needs python3 on PATH
make compare-ast  # minipy's syntax trees against CPython's ast.dump()
make fuzz       # random snippets through both tokenizers; needs python3 too
make fuzz-ast   # random expressions, programs and soup through both parsers
make compare-run  # every tests/run and tests/cycles program through minipy and CPython
make fuzz-eval  # random number expressions through both evaluators
make fuzz-int   # random large ints through both: + - * // % & | ^ << >> /
make fuzz-float # random doubles: minipy's float repr against CPython's
make fuzz-str   # random strs of every kind through both
make fuzz-list  # random list operations: contents and room, against CPython's
make fuzz-dict  # random dict operations: contents and index table, against CPython's
make sweep      # every program through every evaluator trace mode, under ASan
make expected   # rewrite tests/parse, tests/run, tests/cycles and tests/traces; review the diff
```

The code is C11 plus a GCC/Clang format attribute that other compilers
skip. It has been built and tested with Apple clang 21.0.0 on macOS only.

## Use

```sh
./minipy examples/squares.py                  # run a program
./minipy --refs examples/objects.py           # then count the objects left
./minipy --trace-eval examples/squares.py     # the evaluator's steps as JSON
./minipy --trace-heap examples/objects.py     # the objects as JSON
./minipy --trace-ops examples/slots.py        # operators finding their slots
./minipy --trace-int examples/bigint.py       # the digit loops of big ints
./minipy --trace-str examples/strings.py      # strs built and hashed
./minipy --trace-list examples/lists.py       # lists growing, and a tuple
./minipy --trace-dict examples/dicts.py       # a dict's index table and entries
./minipy --trace-names examples/names.py      # the dict that holds the variables
./minipy --trace-gc examples/cycle.py         # containers, their references, and cycles
./minipy --trace-collect examples/collect.py  # each step of the cycle collector
./minipy --trace-gens examples/gens.py        # containers moving up the generations
./minipy --gc-stats tests/cycles/gens-auto.py # what the collections did
./minipy --trace-pool examples/pool.py        # the allocator's pools and blocks
./minipy --alloc-stats examples/pool.py       # what the allocator asked of the system
MINIPY_MALLOC=malloc ./minipy examples/pool.py  # every object from malloc()
./minipy --dis examples/down.py               # the bytecode it compiles to
./minipy --codegen examples/down.py           # the compiler's list, before assembly
./minipy --trace-vm examples/down.py          # each instruction and the stack, as JSON
./minipy --trace-compile examples/down.py     # each instruction the compiler writes
./minipy --walk examples/down.py              # run the tree instead of bytecode
./minipy --asm examples/countdown.asm         # assemble hand-written instructions
./minipy --run-asm examples/countdown.asm     # and run them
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

## What minipy runs

`minipy FILE.py` parses the file, checks that the evaluator can run all of
it, and runs it. The check comes first, so a program that uses something
the evaluator does not run yet prints nothing: like CPython, which
compiles the whole file before running any of it.

Values are objects (`src/object.h`): each starts with a reference count
and a pointer to its type, and a type is an object too, whose type is
`type`. An int is an array of 30-bit digits, least significant first, with
its sign in its digit count, so it grows as large as its value
(`src/intobject.c`); a float is a C `double` (`src/floatobject.c`). `True`
and `False` are ints whose type is `bool`, and comparisons and `not` give
them. `None` is the one object of
type `NoneType`, and `print()` returns it. The names `int`, `bool`, `float`
and `type` are the type objects, `NotImplemented` is the object of that name, and `type(x)` returns the type of `x`. `is`
and `is not` compare objects by address. Every int literal and every
result makes a new object, so `a is b` can be false for two equal ints
where CPython, which shares small ints and constants, gives true.

Operators are not in the evaluator. Each type has a table of number
slots (`NumberMethods` in `src/object.h`, a subset of CPython's
`PyNumberMethods`) and a `richcompare` slot. `binary_op()` reads the
operator's slot in the left operand's type, then in the right one's if
the type or the function differs, and calls them in that order until one
does not return `NotImplemented`; if both decline, it is CPython's
`TypeError`. `rich_compare()` tries the left operand's `richcompare`,
then the right one's with the operation swapped, and falls back to
identity for `==` and `!=`. Truth is `None`, `False`, the type's
`nb_bool`, or, for a type with a length and no `nb_bool`, whether the
length is not 0. The int slots are in `src/intobject.c`. bool is a subclass of
int: it sets only `nb_and`, `nb_xor` and `nb_or`, and `type_ready()` fills
the rest of its slots from int's at start, so `True & True` is `True`
and `True + True` is `2`, as in CPython.

Not done yet: CPython's rule that a right operand whose type is a
subclass of the left one's goes first (no minipy type needs it yet: bool's
own slots hand mixed operands to int's), in-place number slots (`x += 1`
uses `nb_add`; the sequence slots for `+=` and `*=` on a list are there),
and the deprecation warning CPython prints for `~True`.

The int slots add, subtract, multiply and divide digit by digit, as
CPython's `x_add()`, `x_sub()`, `x_mul()` and `x_divrem()` do, without
CPython's faster methods for large ints (Karatsuba multiplication, and
conversions to and from decimal that are better than quadratic). Like
CPython, minipy refuses to convert an int of more than 4,300 decimal
digits to or from text, with CPython's messages; it has no
`sys.set_int_max_str_digits()` to change that. `/` of two ints is a float,
and so is `**` with a negative exponent. Float operations are C's on
doubles, with CPython's rules for `//`, `%` and `**` on top; an int
operand is converted to the nearest double. `int / int` is rounded once
from the exact quotient, except that `ldexp()` rounds it again when the
result is subnormal (below 2**-1022), where CPython rounds once.
Comparisons of an int with a float are exact, as in CPython. A negative
number to a fractional power, a complex number in CPython, stops minipy
with an error.

A str (`src/strobject.c`) is immutable: its length in code points, its
hash, and its code points in the same block as the header, one byte each
if all are below 256, two if all are below 65536, four otherwise, as
CPython's compact strs store them (PEP 393). A literal's UTF-8 is read
into the narrowest of the three; `+` makes a str of the wider of its
operands' kinds. `len()`, indexing with an int (negative from the end),
`+`, `*` by an int, comparisons code point by code point, `str()`,
`repr()` and truth work as in CPython; `+` and `*` reach the str's
sequence slots (`sq_concat`, `sq_repeat`) when no number slot takes the
operands, as in CPython's `PyNumber_Add()` and `PyNumber_Multiply()`.
`repr()` escapes the characters that Python's `str.isprintable()` says are
not printable, from a table of Python 3.15.2's Unicode database
(`src/printable.h`, written by `tools/gen-printable.py`). `print()` writes
`str()` of each argument as UTF-8, with CPython 3.15's `surrogateescape`
handling of lone surrogates on stdout. Not done yet: slices, `in`, the
methods (`s.upper()`), iteration, and formatting. `in` on a str looks
for a substring.

A list (`src/listobject.c`) is a header with the list's size, the number
of item slots it has room for (`allocated`) and a pointer to a separate
array of that many item pointers, as CPython's `PyListObject`. Appending
past the room reallocates the array to `n + n // 8 + 6` slots, rounded
down to a multiple of 4 (or `n` rounded up to a multiple of 4 when that
is further away than the growth), and a list of more than 32 slots
shrinks when its size falls below half of them, as CPython 3.15.2's
`list_resize()` does. A tuple (`src/tupleobject.c`) holds its item
pointers in the same block as its header, exactly as many as it has
items, and keeps its hash once computed (CPython's xxHash-based
`tuple_hash()`). Displays (`[a, b]`, `(a, b)`), `len()`, indexing from
both ends, item assignment on a list (`xs[i] = v`, `xs[i] += v`),
`+`, `*` by an int, `in` (an item equal to the left operand),
`del xs[i]`, `+=` and `*=` (which change a list in place, through
the sequence slots `sq_inplace_concat` and `sq_inplace_repeat`, and make
a new tuple), comparisons item by item (an item is equal to itself, as in
CPython), `hash()` of a tuple, `repr()` (a list inside itself shows as
`[...]`), and truth work as in CPython. `xs += y` takes a list, a tuple
or a str. There are no attributes yet, so `xs.append(v)` and `xs.pop()`
(and `xs.pop(i)`) are recognised as calls by their shape; on anything but
a list they raise CPython's `AttributeError`. A display gets exactly as
many slots as it has items: CPython gives a display of three or more
constants an even number (it compiles it to an empty list extended by a
constant tuple). CPython also keeps one shared empty tuple and a free list
of up to 2,000 tuples of each size from 1 to 20; minipy allocates every
tuple with `malloc()`. Not done yet: slices, iteration, the other
methods, and the cycle collector: a list that contains itself is never
freed, and `--refs` counts it as left alive.

A dict (`src/dictobject.c`) is a header with its number of items
(`used`) and a pointer to a keys object, NULL until the first key
arrives. The keys object holds an index table of a power of two slots,
each 1, 2, 4 or 8 bytes wide as the table's size needs, followed by an
array of entries (hash, key, value) in the order they were added, room
for two thirds of the slots. A key's slot is found from its hash by
CPython's probing (`i = (5*i + 1 + perturb) & mask`, `perturb` shifted
right by 5 at each step), and a slot holds the number of the key's entry,
"empty", or "dummy" for a key deleted. Deleting a key leaves a dummy in
its slot and clears its entry; a later key may reuse the dummy's slot,
not the entry. When no entry is left at the end of the array, the table
is rebuilt for the smallest power of two of at least `used * 3` slots,
with the live entries copied in order. A display of more than 5 items
gets a table for its size up front. All of this is CPython 3.15.2's
`dictobject.c`, for its general table; CPython also has a smaller entry
for dicts whose keys are all strs, and tables of keys shared between
the instances of a class, which minipy does not. `d[k]`, `d[k] = v`,
`d[k] += v`, `del d[k]`, `k in d`, `len()`, `==` and `!=` (the same keys
with equal values, in any order), `repr()` (a dict inside itself shows as
`{...}`) and truth work as in CPython, with its `KeyError` and its
`TypeError` for an unhashable key. Not done yet: the methods
(`d.get()`, `d.items()`), iteration, `|`, and dict comprehensions.

`del` deletes variables and items: `del x`, `del xs[i]`, `del d[k]`, and
several at once (`del a, b[1]`); the parser accepts any target, and the
evaluator refuses attributes.

`import gc` and `import sys` are the only imports. There are no module
objects, so a call of one of their functions is recognized by its shape,
and these are the ones minipy has, with CPython's arguments and errors:
`gc.collect()` and `gc.collect(generation)`, which return the number of
unreachable containers found, `gc.get_count()`, `gc.get_threshold()`,
`gc.set_threshold(t0[, t1[, t2]])`, `gc.enable()`, `gc.disable()` and
`gc.isenabled()`; `sys.getrefcount(x)`, `sys.intern(s)`,
`sys._is_immortal(x)` and `sys._is_interned(s)`. A wrong number of
arguments, or another name, is refused before the program runs.

## Shared objects

The ints from -5 to 1024 are made once, in a static array, when minipy
starts (`int_small_init()` in `src/intobject.c`), and every computation
that comes to one of them returns it instead of a new object, as CPython
3.15 does: `int_new()` before allocating, `finish()` after the digit
loops, as CPython's `maybe_small_long()`. A str constant made only of
ASCII letters, digits and underscores is interned the first time it is
evaluated: equal constants are one object, kept in a table that holds no
reference to it, and freed by its count like any other (`str_intern()`
in `src/strobject.c`, after CPython's `intern_common()`). The names'
strs are interned too, and immortal. `sys.intern()` interns any str.

An immortal object is one whose count is at least `IMMORTAL_REFCNT`,
`3 << 30`, CPython's value on 64-bit machines: `incref()` and `decref()`
test for it and leave the count alone, so it is never freed by its
count. The static objects (`None`, `True`, `False`, `NotImplemented`, the
types), the small ints and the names' strs are immortal;
`sys.getrefcount()` of one is 3221225472, as in CPython. The immortal
interned strs are freed at the very end, after the last collection
(`str_interned_clear()`).

`hash()` works for ints, floats, bools, strs, tuples of hashable items,
`None` and the types; a list is unhashable, as in CPython. Ints
and floats hash to their value modulo 2**61 - 1, as in CPython, so equal
numbers hash alike. A str hashes its code points' bytes as stored, with
SipHash-1-3, and keeps the result in the object, so it is computed once.
CPython keys SipHash with a random secret at each start unless
`PYTHONHASHSEED` is set; minipy's key is 0, so its str hashes are
CPython's under `PYTHONHASHSEED=0`, and the same at every run. Types and
`NotImplemented` hash by address, as in CPython, so their hashes differ
from CPython's.

`and`, `or` and `x if c else y` work as in Python
and return one of their operands. `//` and `%` round down, as Python's
do, not toward zero as C's do; `>>` of a negative number rounds down too.

Statements: expression statements, `print(...)` with positional
arguments, assignment to names and to list items (`a = b = 1`, `xs[0] = 1`),
augmented assignment to a name or an item, `del` of items, `if`/`elif`/`else`, `while`/`else`, `break`, `continue` and `pass`.
Variables are global; there are no functions yet. They are entries in a
dict, as a module's are in CPython (its `globals()`): the key is a str
object made once for each name the program uses, before it runs, as
CPython's compiler puts each name once in a code object's `co_names`, and
each use of the name finds its entry with that same object. Storing a
name is `dict_setitem()`, as CPython's `STORE_NAME` is `PyDict_SetItem()`;
reading one searches the dict, then, for a name not in it, the names that
need no assignment (the types and `NotImplemented`); `del x` deletes the
entry, with CPython's `NameError` if there is none.

Errors while running stop the program with
`FILE:LINE:COLUMN: error: NAME: MESSAGE`, after the output printed so far:

- `NameError: name 'x' is not defined`, `ZeroDivisionError: division by
  zero`, `ZeroDivisionError: zero to a negative power`, `ValueError:
  negative shift count`, and `TypeError` when no slot takes the operands,
  with CPython's messages;
- `OverflowError: int too large to convert to float`, `OverflowError:
  (34, 'Result too large')` for a float `**` past the largest double
  (the text of `ERANGE` as macOS's C library words it),
  `OverflowError: too many digits in integer` for a shift count past 64
  bits, and `ValueError: Exceeds the limit (4300 digits) ...`, with
  CPython's messages;
- `TypeError`, `IndexError`, `AttributeError` and `MemoryError` from
  lists and tuples (`[1][1]`, `(1,)[0] = 2`, `[].pop()`, `hash([])`,
  `(1,).append(2)`, `[1] * 2 ** 62`), with CPython's messages, except
  that CPython's traceback adds a "Did you mean" hint to some
  `AttributeError`s;
- `KeyError` and `TypeError` from dicts (`{}["a"]`, `del {}[1]`,
  `{[1]: 2}`, `{} < {}`), `TypeError` from `in` (`1 in 5`, `1 in "a"`)
  and from `del` of a tuple's item, with CPython's messages;
- `TypeError`, `IndexError` and `OverflowError` from strs (`"a" + 1`,
  `"ab"[2]`, `"a" * 2.5`, `"ab" * 2 ** 62`), `len()` of an int, a
  subscript of an int, and `UnicodeEncodeError` for `print()` of a str
  with a surrogate it cannot write, with CPython's messages;
- `complex numbers are not supported: a negative number to a fractional
  power`, for `(-8) ** 0.5`.

Refused before running, with an error: `def` and calls other than
`print()`, `type()`, `len()`, `str()`, `repr()`, `hash()`, `xs.append()`
and `xs.pop()`, those functions as values (functions are not objects yet;
`str` and `type` are also types, and are values), `return`, `...`, set
displays, other attributes, slices, `@`, `del` of an attribute or of
one of those functions, assignment to
anything but a name or an item, or to one of those functions' names, int
literals of more than 4,300 digits (with CPython's message), and `break`, `continue` or `return` outside a loop or
function, with CPython's messages for those three.

`--trace-eval` writes one JSON frame per step of the evaluator: a
statement started, an expression's value computed, a variable stored, a
line printed, a branch taken.

`--refs` runs the program, then prints on stderr how many objects are
still alive, how many were made and freed (not counting the dict of
variables and the names' strs, which the interpreter makes before the
program runs and frees after it, nor the small ints, which are never
made or freed), and any static object (`None`, `True`, `False`, the
types) whose count is not back where it started. Since lesson 18 the
static objects are immortal, and that line always says they are back:
a missing `incref()` of `None` can no longer be seen, and does no harm.
Instances do not count as references to their type, since the types are
static. When
the program freed objects nested deeper than 1,000, it also says how many
frees were put off (below).

The debug build, `make minipy-debug`, compiles the same sources with
`REF_DEBUG` defined, as CPython's debug build defines `Py_REF_DEBUG`. It
keeps a total of the references held: each new object adds 1, each
`incref()` 1, each `decref()` takes 1 away, as `sys.gettotalrefcount()`
counts them in CPython's debug build. And it links every heap object
into a list while it is alive, through two pointers added to the object
header, as CPython's `Py_TRACE_REFS` build did until 3.12, with each
object's number in the order the program made it (the interpreter's own
objects get 0). `./minipy-debug --refs` prints the total, which
should be 0 at the end, and each object left alive with its type, number,
count and repr, before the line above. As in CPython, references to
immortal objects are not in the total: `incref()` and `decref()` return
before they count, and a str made immortal takes its count out of the
total, as CPython's `immortalize_interned()` does.

The rules for references, new, borrowed and taken over, are in the
comment above `incref()` in `src/object.h`, and every function's comment
says which it takes and returns. When a count reaches 0,
`object_dealloc()` calls the type's `dealloc` slot, which gives back the
object's references to what it holds, and so can free those in turn.
Past 1,000 frees one inside the other, as CPython's `_Py_Dealloc()` does
when the C stack runs low, `object_dealloc()` puts the object on a stack
instead, and the outermost free frees what was put there once its own
work is done: a list nested a million deep is freed without a million
nested C calls (`tests/run/free-deep.py`). CPython measures the C stack
left, not the depth, and chains the objects through their GC headers;
minipy counts the depth and keeps a `realloc()`ed array.

`--trace-heap` writes one JSON frame per expression's value, assignment,
`del` of a name, expression statement and variable released at the end:
the variables, the objects they point at with their counts, and the type
objects. A frame that frees an object names the objects freed in turn.
The immortal objects a program comes to, small ints and the names' strs,
are drawn with the static ones, by their repr.

`--trace-ops` writes one JSON frame per step of `binary_op()`, or of
`inplace_op()` for `+=` and `*=`: the operands, the slot read in each
operand's type, the function called and what it returned, and the
sequence slot called when no number slot takes `+` or `*`.

`--trace-int` writes one JSON frame per chunk of nine decimal digits read
from an int literal, per column `x_add()` adds, and per digit folded into
the base 10**9 array when an int is converted to decimal: the digits, the
carry, and the arithmetic in the caption.

`--trace-str` writes one JSON frame per str read from UTF-8 (a literal, or
the result of `str()` or `repr()`), per `+` of two non-empty strs, and per
`hash()` of a str: the str's header fields and its code points, each drawn
as many bytes wide as the str's kind.

`--trace-list` writes one JSON frame per top-level statement that makes
or changes a list or tuple, or assigns a name: each list or tuple a
variable names, with its header fields and its item slots (a list's spare
slots drawn empty), and a caption saying what `list_resize()` did.

`--trace-dict` writes one JSON frame per top-level statement that makes,
reads or changes a dict, or assigns a name: each dict a variable names,
with its header, its keys object's header, the index table slot by slot
and the entries, and a caption saying which slots each search looked at
and what they held, which slot a new key took, and when and why the
table was rebuilt. It leaves out the dict that holds the variables;
`--trace-names` draws that one alone, a frame per top-level statement,
with every search a name's use makes.

`--trace-gc` writes one JSON frame per top-level statement, and one more
after the variables are gone: the variables that refer to a list, tuple
or dict, and every list, tuple and dict alive, with its count and its
items, an item that is a container drawn as a pointer to it. Its caption
names the containers made and freed and the counts that changed, and
each container alive that no variable reaches, with the containers whose
references keep its count above 0: a reference cycle, which reference
counting alone never frees.

`--trace-collect` writes one JSON frame per step of each collection, from
`gc.collect()`, from an automatic collection and from the collection at
the end of the program: the containers of the generation being
collected (with the younger ones merged in) and the unreachable list,
each container with its count, its `gc_refs` while the collector
computes them, and its items, and a caption saying what the step did.

`--trace-gens` writes one JSON frame after each top-level statement and
three for each collection (when it starts, when it has found what is
unreachable, when it has freed that and moved the survivors up): the
variables that refer to a container, and the containers of each
generation, with its count and threshold.

`--gc-stats` runs the program, then prints on stderr, for each
generation, how many collections of it ran, how many containers they
examined and how many they found unreachable, as CPython's
`gc.get_stats()` counts collections, candidates and collected. The
collection at the end of the program is not counted.

## The object allocator

Every object's memory comes from `object_malloc()` and goes back through
`object_free()` (`src/obmalloc.c`), after CPython's pymalloc
(`Objects/obmalloc.c`), with its 64-bit sizes: a request of up to 512
bytes is rounded up to a multiple of 16, its size class, and served from
a pool of 16 KiB that holds blocks of that one size; pools are cut from
arenas of 1 MiB, asked of the system with `mmap()`. A freed block goes on
the front of its pool's free list and is the next one handed out. A pool
whose blocks are all free goes back to its arena, and an arena whose
pools are all free is given back to the system, except one, which is
kept, as CPython keeps one. `object_free()` tells its own blocks from
`malloc()`'s by looking the address up in a two-level table with a bit
for each arena, after CPython's radix tree. Larger requests, and the
items of lists, the tables of dicts and other memory that is not an object,
go to `malloc()`.

`MINIPY_MALLOC=malloc` in the environment sends every object to
`malloc()` and `free()` instead, as `PYTHONMALLOC=malloc` does for
CPython. Under AddressSanitizer, the pools poison every free block, so a
use after free is still reported, as `use-after-poison`, but without the
stack of the free; with `MINIPY_MALLOC=malloc` AddressSanitizer sees
each object as an allocation of its own and reports a
`heap-use-after-free` with both stacks. `make check` runs the tests both
ways.

`--alloc-stats` runs the program, then prints on stderr what the
allocator did: the blocks handed out and given back, the pools taken,
the arenas allocated and freed, and the calls to the system and the
bytes asked; with `MINIPY_MALLOC=malloc`, the `malloc()` and `free()`
calls. `--trace-pool` writes one JSON frame before the program and one
after each top-level statement: each pool in use with its blocks, the
object in each or `free`, and its free list. The debug build's objects
are 24 bytes larger, so its pools differ.

## Bytecode

`src/opcode.h` has the instructions, with CPython 3.15's names and numbers
and their effect on the stack; `make compare-opcodes` checks the table
against `dis`. `src/code.c` is the code object: `assemble()` turns a list
of instructions with labels into two-byte code units, works out the
distances of the jumps and the depth of the stack before every
instruction, and refuses code whose stack would underflow or have two
depths in one place. `src/asm.c` reads such a list from a text file.

`src/compile.c` follows CPython's `Python/codegen.c` and writes the same
instructions, with the same arguments and positions: `make
compare-codegen` compares them for every test program and for random
ones. CPython's optimizer, the step after that, is left out, so
`python3 -m dis` shows shorter code.

`src/vm.c` is the loop: a switch with a case for each opcode. Built-in
functions, methods and the modules `gc` and `sys` are objects inside it,
since the stack holds nothing else, but a program still cannot use one as
a value. `make compare-walk` runs every test program as bytecode and by
walking the tree.

## The cycle collector

`src/gc.c` follows CPython's `Python/gc.c`, generations included. Every
list and dict, and every tuple made with a container among its items, is
allocated with a `GCHead` in front (`src/gc.h`) and linked into the list
of generation 0; their types have `traverse` and, except the tuple,
`clear` slots. A collection of a generation merges the younger ones into
it, copies each count into `gc_refs`, subtracts the references the
containers hold to each other, moves the containers with nothing left to
an unreachable list (and back again when a reachable one turns out to
refer to them), then clears each unreachable one, which lets the counts
free the ring. What survives moves up a generation. A reference from a
container in an older generation is not subtracted, so it keeps what it
refers to alive until that generation is collected too.

Collections start as CPython's do. Generation 0's count is the number of
containers allocated less the number freed since it was last collected;
when it passes its threshold (2000), the evaluator collects before its
next statement, choosing the oldest generation whose count passes its
threshold: generation 1's (10) counts collections of generation 0, and
generation 2's (10) collections of generation 1, with CPython's extra
rule that a collection of generation 2 waits until a quarter as many
containers have reached it as survived the last one. A program also
collects with `gc.collect()`, and once when it ends, after its variables
are gone. There are no finalizers or weak references.

## What the parser accepts

Statements: expressions, assignments (`a = b = 1`, with names,
attributes, subscripts, tuples and lists as targets), augmented
assignments (`n += 1`), `pass`, `break`, `continue`, `return`, `if` with
`elif` and `else`, `while` with `else`, `import` of one or more plain
names, and `def` with positional
parameters and default values, and `del` with one or more targets
(names, attributes, subscripts, and tuples and lists of them). A chain of `elif` clauses may have at most
1,000 of them; CPython has no fixed limit. Several simple statements may share a line
with `;`, and a block may be on the header's line (`if x: y = 1`). It
rejects, with "... not supported": `for`, `with`, `try`, `class`, `async`,
`global`, `nonlocal`, `from`, `raise`, `assert`, decorators,
annotations, `*`, `**` and `/` in parameters, and dotted names and `as`
in imports.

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
the expected `--trace-decide` output, `NAME.eval.json` the expected
`--trace-eval` output, `NAME.heap.json` the expected `--trace-heap`
output, `NAME.ops.json` the expected `--trace-ops` output, `NAME.int.json`
the expected `--trace-int` output, `NAME.str.json` the expected
`--trace-str` output, `NAME.list.json` the expected `--trace-list`
output, `NAME.dict.json` the expected `--trace-dict` output,
`NAME.names.json` the expected `--trace-names` output, `NAME.gc.json`
the expected `--trace-gc` output, `NAME.collect.json` the expected
`--trace-collect` output, `NAME.gens.json` the expected `--trace-gens`
output and `NAME.pool.json` the expected `--trace-pool` output (not
checked with the debug build or `MINIPY_MALLOC=malloc`). The expected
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
CPython too, with `PYTHONHASHSEED=0`, and lists the differences; the ones minipy makes on purpose
(no complex numbers, slices or functions yet, no shared ints) are
listed with their reason in `tests/compare-run.py`. `tests/run.sh` also
runs every one of them with `--refs` and fails if any object is left
alive or any static object's count is not back to 1.

`tests/cycles/NAME.py` is a program that makes reference cycles, `NAME.out`
its expected output and `NAME.refs` the expected last line of its `--refs`
report, which, since the collection at the end frees the cycles, says
that no object is left. The `collect*.py` programs print what
`gc.collect()` returns, and the `gens-*.py` programs what collections of
each generation find and the counts they leave. `make compare-run` runs these with CPython too. `make fuzz-eval`
runs 3,000 random expressions of ints, large ints and floats through minipy
and checks each against CPython's value (as `repr()` prints it) or
exception, or, where minipy must stop with an error of its own, that it
does; it leaves out the cases where minipy may round differently (listed
in the script). It runs minipy with `--refs` and fails on a run that
leaves an object alive. `make fuzz-int` checks `+ - * // % & | ^ << >>`,
`/` (where the result is a normal double), `<` and `==`, and comparisons
with a float, on 1,500 random pairs of ints of up to about 1,500 bits,
some chosen to make long division correct its guesses. `make fuzz-float`
checks the repr of 120,000 doubles: random bit patterns and quotients of
random ints. `make fuzz-str` makes 1,200 random strs of every kind
(lone surrogates included) and checks `repr()`, `len()`, `hash()` (CPython
with `PYTHONHASHSEED=0`), `+` with the next one, `*` by -1 to 3, every
index from both ends, `==`, `<` and `>=`, and `print()`, then an index one
past each end of 150 of them. `make fuzz-list` runs 1,200 random list
operations (append, pop, `+=` of a list, tuple or str, `*=`, item
assignment, and replacing the list) and checks the list's contents after
each against CPython's, and its size and room, from `--trace-list`,
against CPython's `len()` and the slots `sys.getsizeof()` shows; then
`==`, `!=` and the orderings between random nested lists and tuples, and
`hash()` of the tuples. `make fuzz-dict` runs three programs of random
dict operations (new and existing keys set, keys deleted, read and tested
with `in`, the dict replaced by a display) for each of three seeds, one
with non-str keys chosen to collide, one with str keys, one with both,
and checks the dict after each operation against CPython's; for the
first two it also checks the index table slot by slot, the table's size,
`usable` and the number of entries, read from CPython's memory with
`ctypes` (the docstring says how).

`make sweep` runs every program in `tests/run`, `tests/cycles` and
`examples` through each of the evaluator's trace modes (`--trace-eval` to
`--trace-pool`)
with the AddressSanitizer build, and fails on a crash or on output that
is not valid JSON. A trace writes bytes that are not UTF-8, such as
those `print()` writes for a str with lone surrogates, as `\udcXX`
escapes.

`make check` builds with AddressSanitizer and UBSan, with UBSan set to stop
the program at the first undefined behaviour, and runs the tests again;
then once more with the debug build, whose `--refs` total must be 0 for
every program in `tests/run`. Apple clang's AddressSanitizer does not
support leak detection on macOS, so the `--refs` counts are the tests'
only check for objects never freed.

`tests/refbugs/` holds two planted reference counting bugs, small C
programs over minipy's objects (`src/` without `main.c`): `leak.c`
forgets a `decref()`, `uaf.c` an `incref()`. `make refbugs` builds each
with `REF_DEBUG` and with AddressSanitizer at `-O0`, and
`tests/refbugs.sh`, part of `make check`, checks that the debug build
lists the leaked ints (`leak-debug.out`), that AddressSanitizer stops
`uaf.c` with `MINIPY_MALLOC=malloc` with a heap-use-after-free report
whose read is in `dict_dealloc()` and whose free is in `int_dealloc()`,
and that with the pools it stops it with a use-after-poison report of
the same read.

`tests/obmalloc.c` tests the allocator on its own: a freed block handed
out again, the size classes, requests sent to `malloc()`, and arenas
given back. `make check` builds and runs it with and without
AddressSanitizer, which also checks that a freed block is poisoned.

`make expected` rewrites the expected parser outputs, program outputs and
traces after a change; review the diff.

## Recording the course's outputs

`tools/record_lessonNN.sh OUTDIR [TAG]` rebuilds minipy at the tag a
lesson of the course links, in a temporary directory, and runs there every
command whose output the lesson shows, with the python3 on PATH (CPython
3.15.2, 64-bit, default build: the CPython scripts read dict internals with
`ctypes` at that build's offsets). Each writes OUTDIR/NAME.txt, transcripts
of the commands and their output, and trace.json, the lesson's figure. The
scripts the commands run, `ex/` and `cpy/`, are in `tools/lessonNN/`, and
the lessons show them in full. For lessons 12 to 16, which are generated
from `tools/lessonNN/lesson.tmpl` (code excerpts from the tagged tree and
CPython's, outputs from the transcripts), setting `CPYTHON` to a CPython
v3.15.2 checkout also writes OUTDIR/index.md. Recorders exist from
lesson 11 on. Lesson 14's also needs `PYDEBUG`, the `python.exe` of a
CPython v3.15.2 build configured `--with-pydebug`, which it runs as
`python3.15d`.

## Licence

MIT, see `LICENSE`.

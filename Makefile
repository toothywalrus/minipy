# minipy: `make` builds ./minipy, `make test` runs the tests.
CC ?= cc
CFLAGS ?= -O2 -g
CFLAGS += -std=c11 -Wall -Wextra -Werror -pedantic

SRC = src/main.c src/tokenizer.c src/trace.c src/arena.c src/ast.c src/literal.c \
      src/parser.c src/ptrace.c src/strace.c src/dtrace.c src/eval.c src/etrace.c src/htrace.c src/otrace.c src/itrace.c src/utrace.c src/ltrace.c src/mtrace.c src/gtrace.c src/gc.c src/ctrace.c src/gentrace.c src/pooltrace.c src/object.c src/obmalloc.c src/intobject.c src/floatobject.c src/strobject.c src/listobject.c src/tupleobject.c src/dictobject.c \
      src/opcode.c src/code.c src/asm.c src/compile.c src/comptrace.c src/vm.c src/vtrace.c
HDR = src/token.h src/tokenizer.h src/trace.h src/arena.h src/ast.h src/literal.h src/printable.h \
      src/parser.h src/ptrace.h src/strace.h src/dtrace.h src/eval.h src/etrace.h src/htrace.h src/otrace.h src/itrace.h src/utrace.h src/ltrace.h src/mtrace.h src/gtrace.h src/gc.h src/ctrace.h src/gentrace.h src/pooltrace.h src/object.h src/obmalloc.h \
      src/opcode.h src/code.h src/asm.h src/compile.h src/comptrace.h src/vm.h src/vtrace.h

minipy: $(SRC) $(HDR)
	$(CC) $(CFLAGS) -o $@ $(SRC)

# The same program built with AddressSanitizer and UBSan, for `make check`.
minipy-asan: $(SRC) $(HDR)
	$(CC) $(CFLAGS) -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined \
	    -fno-omit-frame-pointer -o $@ $(SRC)

# The debug build: REF_DEBUG keeps a total of the references held and a
# list of the live objects, which --refs prints at the end.
minipy-debug: $(SRC) $(HDR)
	$(CC) $(CFLAGS) -DREF_DEBUG -o $@ $(SRC)

# The planted reference counting bugs of tests/refbugs, each a small C
# program over minipy's objects, built with the debug build's REF_DEBUG and
# with AddressSanitizer, -O0 so that every function shows in a report.
LIBSRC = $(filter-out src/main.c,$(SRC))
REFBUGS = leak uaf
refbugs: $(REFBUGS:%=tests/refbugs/%-debug) $(REFBUGS:%=tests/refbugs/%-asan)
tests/refbugs/%-debug: tests/refbugs/%.c $(LIBSRC) $(HDR)
	$(CC) $(CFLAGS) -DREF_DEBUG -Isrc -o $@ $< $(LIBSRC)
tests/refbugs/%-asan: tests/refbugs/%.c $(LIBSRC) $(HDR)
	$(CC) $(CFLAGS) -O0 -fsanitize=address,undefined -fno-omit-frame-pointer -Isrc -o $@ $< $(LIBSRC)

# The object allocator on its own, with and without AddressSanitizer.
tests/obmalloc-test: tests/obmalloc.c src/obmalloc.c src/obmalloc.h
	$(CC) $(CFLAGS) -Isrc -o $@ tests/obmalloc.c src/obmalloc.c
tests/obmalloc-asan: tests/obmalloc.c src/obmalloc.c src/obmalloc.h
	$(CC) $(CFLAGS) -O1 -fsanitize=address,undefined -fno-omit-frame-pointer -Isrc -o $@ \
	    tests/obmalloc.c src/obmalloc.c

test: minipy
	sh tests/run.sh ./minipy

check: test minipy-asan minipy-debug refbugs tests/obmalloc-test tests/obmalloc-asan
	tests/obmalloc-test
	tests/obmalloc-asan
	sh tests/run.sh ./minipy-asan
	MINIPY_MALLOC=malloc sh tests/run.sh ./minipy-asan
	sh tests/run.sh ./minipy-debug
	sh tests/refbugs.sh

# Not part of `make test`: needs python3 (CPython 3.15) on PATH.
compare: minipy
	sh tests/compare-cpython.sh ./minipy

# minipy's syntax trees against CPython's ast.dump(); also needs python3.
compare-ast: minipy
	python3 tests/compare-ast.py ./minipy

# Random snippets through minipy and CPython; also needs python3.
fuzz: minipy
	for seed in 1 2 3; do python3 tests/fuzz-cpython.py ./minipy $$seed 4000 || exit 1; done

# Random expressions and token soup through both parsers.
fuzz-ast: minipy
	for seed in 1 2 3; do python3 tests/fuzz-ast.py ./minipy $$seed 1000 || exit 1; done

# Every tests/run program through minipy and CPython; also needs python3.
compare-run: minipy
	python3 tests/compare-run.py ./minipy

# The opcode table against CPython's dis and opcode modules.
compare-opcodes:
	python3 tests/compare-opcodes.py

# The compiler's instructions against CPython's, for every test program and
# for random ones. Needs a CPython with its test modules (_testinternalcapi).
compare-codegen: minipy
	python3 tests/compare-codegen.py ./minipy
	for seed in 1 2 3; do python3 tests/fuzz-codegen.py ./minipy $$seed 500 || exit 1; done

# Every test program as bytecode and by walking the tree.
compare-walk: minipy
	python3 tests/compare-walk.py ./minipy

# Random number expressions through both evaluators.
fuzz-eval: minipy
	for seed in 1 2 3; do python3 tests/fuzz-eval.py ./minipy $$seed 1000 || exit 1; done

# Random large ints through both: + - * // % & | ^ << >> and comparisons.
fuzz-int: minipy
	for seed in 1 2 3; do python3 tests/fuzz-int.py ./minipy $$seed 500 || exit 1; done

# Random doubles: minipy's float repr against CPython's.
fuzz-float: minipy
	for seed in 1 2 3; do python3 tests/fuzz-float.py ./minipy $$seed 20000 || exit 1; done

# Random strs of every kind: repr, len, hash, +, *, indexing, comparisons.
fuzz-str: minipy
	for seed in 1 2 3; do python3 tests/fuzz-str.py ./minipy $$seed 400 || exit 1; done

# Random list operations: contents and, from sys.getsizeof(), the room
# list_resize() leaves; then comparisons and hashes of nested lists and tuples.
fuzz-list: minipy
	for seed in 1 2 3; do python3 tests/fuzz-list.py ./minipy $$seed 400 || exit 1; done

# Random dict operations, the dict printed after each, and its index table
# read from CPython's memory with ctypes: see the docstring of fuzz-dict.py.
fuzz-dict: minipy
	for seed in 1 2 3; do python3 tests/fuzz-dict.py ./minipy $$seed 400 || exit 1; done

# Every program through every evaluator trace mode under AddressSanitizer:
# no crash, and JSON that parses.
sweep: minipy-asan
	sh tests/sweep-traces.sh ./minipy-asan

# Rewrite the expected parser outputs (tests/parse), program outputs
# (tests/run) and traces (tests/traces) from the current build. Review the diff.
expected: minipy
	python3 tests/record-expected.py ./minipy

clean:
	rm -f minipy minipy-asan minipy-debug tests/refbugs/*-debug tests/refbugs/*-asan \
	    tests/obmalloc-test tests/obmalloc-asan
	rm -rf minipy.dSYM minipy-asan.dSYM minipy-debug.dSYM tests/refbugs/*.dSYM

.PHONY: test check refbugs compare compare-ast compare-run compare-opcodes compare-codegen compare-walk fuzz fuzz-ast fuzz-eval fuzz-int fuzz-float fuzz-str fuzz-list fuzz-dict sweep expected clean

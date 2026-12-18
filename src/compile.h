/* The compiler: from a syntax tree to a code object.
 *
 * It follows CPython's Python/codegen.c function by function, so that the
 * instructions it writes can be compared with CPython's one by one
 * (tests/compare-codegen.py). What CPython does next, its optimizer
 * (Python/flowgraph.c), minipy leaves out.
 */
#ifndef MINIPY_COMPILE_H
#define MINIPY_COMPILE_H

#include "ast.h"
#include "code.h"

/* What the compiler just did, for --trace-compile. */
typedef struct {
    const Expr *expr;           /* the innermost node being compiled... */
    const Stmt *stmt;           /* ...or the statement */
    const InstrSeq *seq;        /* the instructions so far */
    int label;                  /* a label just placed, or -1 */
} CompileStep;

typedef void (*CompileHook)(void *ctx, const Code *c, const CompileStep *step);

/* Compile a module that eval_check() let through. gc_imported and
   sys_imported say whether it imports them anywhere, which changes how a
   call of gc.collect() is compiled. With out given, the instruction list is
   also printed before assembly, one "opcode argument line end_line column
   end_column" per line (--codegen). */
void compile_module(Code *c, const Module *m, const bool imported[2], FILE *out,
                    CompileHook hook, void *hook_ctx);

#endif

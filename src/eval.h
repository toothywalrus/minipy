/* The evaluator: run a syntax tree by walking it.
 *
 * At lesson 5 the only values are C integers, int64_t. Python's ints grow
 * as large as a result needs, so where a result does not fit in 64 bits
 * minipy stops with an OverflowError that CPython would not raise. Before
 * anything runs, eval_check() rejects the parts of the tree the evaluator
 * cannot run yet, the way CPython compiles a whole file before running any
 * of it.
 */
#ifndef MINIPY_EVAL_H
#define MINIPY_EVAL_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "ast.h"

/* What the evaluator just did, for --trace-eval. */
typedef enum {
    ESTEP_VALUE,    /* an expression has its value: expr, value */
    ESTEP_STORE,    /* a name was assigned: name, value */
    ESTEP_PRINT,    /* print() wrote a line: text */
    ESTEP_BRANCH,   /* if or while chose: stmt, value (the test) */
    ESTEP_ERROR,    /* the program stopped with an error */
    ESTEP_CALL,     /* exec_stmt() or eval() was entered: stmt or expr */
    ESTEP_RETURN    /* ... and returns: stmt or expr */
} EStepKind;

typedef struct Eval Eval;

typedef struct {
    EStepKind kind;
    const Stmt *stmt;
    const Expr *expr;
    int64_t value;
    const char *name;
    const char *text;
} EStep;

typedef void (*EvalHook)(void *ctx, const Eval *ev, const EStep *step);

/* A global variable. Lookup is a linear search; CPython keeps globals in
   a dict, which minipy will have in lesson 11. */
typedef struct {
    const char *name;
    int64_t value;
} Var;

struct Eval {
    FILE *out;                  /* where print() writes; NULL: nowhere */
    Var *vars;
    int nvars, cap;

    const char *error;          /* set once; evaluation stops */
    char error_buf[200];
    int error_line, error_col;

    EvalHook hook;              /* optional, for --trace-eval */
    void *hook_ctx;
};

void eval_init(Eval *ev, FILE *out);
bool eval_check(Eval *ev, const Module *m);     /* false, with ev->error set */
bool eval_module(Eval *ev, const Module *m);    /* false on a runtime error */
void eval_free(Eval *ev);

#endif

/* --trace-eval: the evaluator's steps as JSON, one frame per step, in the
 * shape of the course's "pyc-ast" step-through widget. Each frame shows the
 * program with the current line marked, the exec_stmt() and eval() calls
 * running, the variables and the printed lines, and the tree of the
 * statement being run with the value of each node evaluated so far.
 */
#ifndef MINIPY_ETRACE_H
#define MINIPY_ETRACE_H

#include <stdio.h>
#include "eval.h"

#define ETRACE_DEPTH 64         /* deeper calls are run but not drawn */
#define ETRACE_KNOWN 256        /* node values remembered for the tree */
#define ETRACE_LINES 64         /* printed lines kept for the frames */

typedef struct {
    const Stmt *stmt;           /* one of the two is set */
    const Expr *expr;
} ECall;

typedef struct {
    const Expr *expr;
    char text[40];              /* the repr of its value */
} Known;

typedef struct {
    FILE *out;
    const char *src;
    int nlines;
    ECall calls[ETRACE_DEPTH];
    int depth;
    Known known[ETRACE_KNOWN];
    int nknown;
    char *printed[ETRACE_LINES];
    int nprinted;
    const char *changed;        /* the variable stored in this step */
    int frames, statements, expressions;
} ETrace;

void etrace_begin(ETrace *tr, FILE *out, const char *src);
void etrace_step(void *ctx, const Eval *ev, const EStep *step);
void etrace_end(ETrace *tr, const Eval *ev);

#endif

/* --trace-ops: how binary_op() finds the function for an operator, as
 * JSON in the shape of the course's "pyc-heap" step-through widget. Each
 * frame shows the two operands, the types NoneType, bool and int with
 * their number tables, and the slot binary_op() is reading or the
 * function it called; one frame per step of binary_op().
 */
#ifndef MINIPY_OTRACE_H
#define MINIPY_OTRACE_H

#include <stdio.h>
#include "eval.h"

typedef struct {
    FILE *out;
    const char *src;
    const Stmt *stmt;           /* the statement running */
    Object *v, *w, *result;     /* the operands, and the last result */
    const char *op_name;        /* "+" */
    const char *caller;         /* "binary_op" or, for += and *=, "inplace_op" */
    int frames, ops;
} OTrace;

void otrace_begin(OTrace *tr, FILE *out, const char *src);
void otrace_eval_step(void *ctx, const Eval *ev, const EStep *step);
void otrace_end(OTrace *tr, const Eval *ev);

#endif

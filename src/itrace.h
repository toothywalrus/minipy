/* --trace-int: the digit loops of ints of any size, as JSON in the shape
 * of the course's "pyc-digits" step-through widget. A frame is drawn for
 * each chunk of decimal digits int_from_decimal() reads from a literal,
 * each column x_add() adds, and each digit int_to_decimal() folds into its
 * base 10**9 result when print() writes an int. Each frame has rows of
 * digits, least significant first, and a caption with the arithmetic.
 */
#ifndef MINIPY_ITRACE_H
#define MINIPY_ITRACE_H

#include <stdio.h>
#include "eval.h"

typedef struct {
    FILE *out;
    const char *src;
    const Stmt *stmt;           /* the statement running */
    twodigits carry;            /* x_add's carry into the next column */
    int chunks;                 /* chunks read of the literal being parsed */
    int frames;
} ITrace;

void itrace_begin(ITrace *tr, FILE *out, const char *src);
void itrace_eval_step(void *ctx, const Eval *ev, const EStep *step);
void itrace_end(ITrace *tr, const Eval *ev);

#endif

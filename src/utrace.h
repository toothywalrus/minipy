/* --trace-str: how strs are built and hashed, as JSON in the shape of the
 * course's "pyc-str" step-through widget. A frame is drawn when
 * str_from_utf8() reads UTF-8 text into a new str (a literal, or what
 * str() and repr() return), when + joins two strs, and when hash() of a
 * str computes its hash or finds it kept in the object. Each frame has
 * rows: a str's header fields and its code points, each cell as many
 * bytes wide as the str's kind, or the UTF-8 bytes it was read from.
 */
#ifndef MINIPY_UTRACE_H
#define MINIPY_UTRACE_H

#include <stdio.h>
#include "eval.h"

#define UTRACE_STRS 64

typedef struct {
    FILE *out;
    const char *src;
    const Stmt *stmt;           /* the statement running */
    const Object *strs[UTRACE_STRS];  /* the strs made, by number - 1 */
    int nstrs;
    int frames;
} UTrace;

void utrace_begin(UTrace *tr, FILE *out, const char *src);
void utrace_eval_step(void *ctx, const Eval *ev, const EStep *step);
void utrace_end(UTrace *tr, const Eval *ev);

#endif

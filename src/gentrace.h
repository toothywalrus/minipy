/* --trace-gens: the containers in their generations, as JSON in the shape
 * of the course's "board" step-through widget. A frame is drawn after each
 * top-level statement, at three points of each collection (when it starts,
 * when it has found what is unreachable, when it has freed that and moved
 * the survivors up), and once more when the program has ended. It shows
 * the variables that refer to a container, and each generation's
 * containers, in the order of its list, under a label with the
 * generation's count and threshold.
 */
#ifndef MINIPY_GENTRACE_H
#define MINIPY_GENTRACE_H

#include <stdio.h>
#include "eval.h"
#include "gc.h"

typedef struct {
    const Object *o;            /* compared, never read once freed */
    int id;                     /* #1, #2... in the order they were made */
    const char *tname;
    bool freed;                 /* freed since the last frame */
    bool drawn_freed;
    int gen;                    /* its generation in the last frame; -1: not
                                   drawn yet */
} NObj;

typedef struct {
    FILE *out;
    const char *src;
    const Eval *ev;
    NObj *objs;
    int nobjs, cap;
    int depth;                  /* statements entered and not yet left */
    const Stmt *stmt;           /* the top-level statement running */
    int frames;
    int64_t counts[NUM_GENERATIONS];    /* in the last frame */
    bool ending;                /* the collection at the end of the program */
} NTrace;

void ntrace_begin(NTrace *tr, FILE *out, const char *src, const Eval *ev);
void ntrace_eval_step(void *ctx, const Eval *ev, const EStep *step);
void ntrace_ending(NTrace *tr);         /* the variables are gone */
void ntrace_end(NTrace *tr);

#endif

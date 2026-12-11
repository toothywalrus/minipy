/* --trace-pool: the pools of the object allocator (obmalloc.c), as JSON in
 * the shape of the course's "board" step-through widget. A frame is drawn
 * after each top-level statement: for each pool in use, its size class,
 * and its blocks as far as the pool has cut them, each one the object it
 * holds or free, then the order of its free list.
 */
#ifndef MINIPY_POOLTRACE_H
#define MINIPY_POOLTRACE_H

#include <stdio.h>
#include "eval.h"

typedef struct {
    FILE *out;
    const char *src;
    const Eval *ev;
    int depth;                  /* statements entered and not yet left */
    const Stmt *stmt;           /* the top-level statement running */
    int frames;
    struct PoolSeen *seen;      /* the blocks drawn in the last frame */
    int nseen, seen_cap;
    char events[1500];          /* what was handed out and freed, for the caption */
    int handed, freed;
} ATrace;

void atrace_begin(ATrace *tr, FILE *out, const char *src, const Eval *ev);
void atrace_eval_step(void *ctx, const Eval *ev, const EStep *step);
void atrace_end(ATrace *tr);

#endif

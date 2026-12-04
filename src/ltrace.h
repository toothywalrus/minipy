/* --trace-list: how lists and tuples hold their items, as JSON in the
 * shape of the course's "pyc-list" step-through widget. A frame is drawn
 * after each top-level statement, with a row for each list or tuple that
 * a variable names: the object's header fields and its item slots. A
 * list's slots are a separate array, as many as it has room for, the
 * spare ones empty; a tuple's are in the object, exactly as many as it
 * holds. The caption says what list_resize() and the rest did while the
 * statement ran, from the list code's own hook: the first LTRACE_EVENTS
 * steps, and how many more there were (a loop can take many).
 */
#ifndef MINIPY_LTRACE_H
#define MINIPY_LTRACE_H

#include <stdio.h>
#include "eval.h"

#define LTRACE_EVENTS 8
#define LTRACE_OBJECTS 16

typedef struct {
    const Object *o;
    int64_t size, allocated, refcnt;
    const Object **items;       /* copies of the item pointers, to mark changes */
} LSeen;

typedef struct {
    FILE *out;
    const char *src;
    int depth;                  /* statements entered and not yet left */
    const Stmt *stmt;           /* the top-level statement running */
    ListStep events[LTRACE_EVENTS];
    int nevents;
    int dropped;                /* steps past LTRACE_EVENTS, only counted */
    LSeen seen[LTRACE_OBJECTS]; /* how each object looked in the last frame */
    int nseen;
    int frames;
} LTrace;

void ltrace_begin(LTrace *tr, FILE *out, const char *src);
void ltrace_eval_step(void *ctx, const Eval *ev, const EStep *step);
void ltrace_end(LTrace *tr, const Eval *ev);

#endif

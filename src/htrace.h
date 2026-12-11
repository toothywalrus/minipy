/* --trace-heap: the objects as the program runs, as JSON in the shape of
 * the course's "pyc-heap" step-through widget. Each frame shows the
 * variables, the objects they point at with each one's reference count and
 * type pointer, and the type objects, which have the same header. A frame
 * is drawn after each expression gets its value, each assignment, each
 * expression statement and each variable released at the end, and the
 * caption lists the reference counts that changed since the frame before.
 */
#ifndef MINIPY_HTRACE_H
#define MINIPY_HTRACE_H

#include <stdio.h>
#include "eval.h"

#define HTRACE_OBJS 64          /* heap objects drawn at once; more are not drawn */
#define HTRACE_SHARED 16        /* immortal objects drawn besides the statics */

typedef struct {
    Object *o;                  /* compared, never read once freed */
    int id;                     /* int #1, #2... in the order they were made */
    const char *tname;          /* its type's name, kept for once it is freed */
    const char *dealloc;        /* its type's dealloc function, "int_dealloc" */
    char value[48];             /* its repr when made, cut short if long */
    int64_t shown;              /* its count in the frame before, -1 if new */
    bool freed;                 /* freed since the frame before */
} HObj;

typedef struct {
    FILE *out;
    const char *src;
    HObj objs[HTRACE_OBJS];
    int nobjs, made;
    int64_t static_shown[8];
    const Object *shared[HTRACE_SHARED];    /* small ints and immortal strs met */
    int nshared;
    const Stmt *stmt;           /* the statement running */
    const char *changed;        /* the variable stored in this step */
    char printed[200];          /* what print() wrote last */
    int frames;
} HTrace;

/* Starts tracing; frames come from htrace_step() through the evaluator's
   hook. htrace_end() comes after eval_free(), so the frames show the
   variables letting go of their objects. */
void htrace_begin(HTrace *tr, FILE *out, const char *src);
void htrace_step(void *ctx, const Eval *ev, const EStep *step);
void htrace_end(HTrace *tr, const Eval *ev);

#endif

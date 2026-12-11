/* --trace-gc: the containers and the references between them, as JSON in
 * the shape of the course's "pyc-heap" step-through widget. A frame is
 * drawn after each top-level statement and once more when the program has
 * ended and the variables are gone. It shows the variables that refer to
 * a list, tuple or dict, and every list, tuple and dict the program made
 * that is alive, with its count and its items: an item that is a
 * container is drawn as an arrow to it, any other as its repr.
 *
 * The caption lists the containers made and freed and the counts that
 * changed, and names each container alive that no variable can reach,
 * with the containers its references come from: the objects that
 * reference counting alone will never free.
 */
#ifndef MINIPY_GTRACE_H
#define MINIPY_GTRACE_H

#include <stdio.h>
#include "eval.h"

typedef struct {
    Object *o;                  /* compared, never read once freed */
    int id;                     /* #1, #2... in the order they were made */
    const char *tname;
    bool container;             /* a list, tuple or dict: drawn */
    bool freed;
    int64_t refcnt;             /* its count in the frame before; -1 if made
                                   since, -2 once freed and drawn as freed */
} GObj;

typedef struct {
    FILE *out;
    const char *src;
    GObj *objs;
    int nobjs, cap;
    int depth;                  /* statements entered and not yet left */
    const Stmt *stmt;           /* the top-level statement running */
    int frames;
} GTrace;

void gtrace_begin(GTrace *tr, FILE *out, const char *src);
void gtrace_eval_step(void *ctx, const Eval *ev, const EStep *step);
/* After eval_free(): the last frame, with the variables gone. */
void gtrace_end(GTrace *tr, const Eval *ev);

#endif

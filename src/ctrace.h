/* --trace-collect: each step of each collection, as JSON in the shape of
 * the course's "pyc-heap" step-through widget. A frame shows the tracked
 * containers and, during a collection, the unreachable list, each with its
 * count, its gc_refs while update_refs(), subtract_refs() and
 * move_unreachable() use them, and its items: an item that is a container
 * is an arrow to it, any other its repr. The caption says what the step
 * did. Collections happen at gc.collect() and once at the end of the
 * program, after the variables are gone (main.c).
 */
#ifndef MINIPY_CTRACE_H
#define MINIPY_CTRACE_H

#include <stdio.h>
#include "eval.h"
#include "gc.h"

typedef struct {
    const Object *o;            /* compared, never read once freed */
    int id;                     /* #1, #2... in the order they were made */
    const char *tname;
    bool freed;                 /* freed since the last frame */
    bool shown;                 /* drawn alive in a frame */
    bool drawn_freed;
    bool was_unreachable;       /* in the unreachable list in the last frame */
    int64_t gc_refs;            /* in the last frame; -1: not shown */
    int64_t outside;            /* gc_refs as subtract_refs() left it */
} CObj;

typedef struct {
    FILE *out;
    const Eval *ev;
    CObj *objs;
    int nobjs, cap;
    int frames;
    bool ending;                /* the collection at the end of the program */
    bool show_refs;             /* between update_refs() and the end of the scan */
    bool empty;                 /* the collection under way has nothing to do:
                                   one frame for it, not one per step */
    GCHead *young;              /* the list the collection is working on */
    int generation;             /* and the generation it belongs to */
} CTrace;

void ctrace_begin(CTrace *tr, FILE *out, const Eval *ev);
void ctrace_ending(CTrace *tr);         /* the next collection is the last */
void ctrace_end(CTrace *tr);

#endif

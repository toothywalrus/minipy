/* The cycle collector: finds the containers that only other containers
 * refer to, in rings that reference counting alone never frees, and
 * frees them. After CPython's Modules/gcmodule.c and Python/gc.c, with
 * one list of tracked objects and no generations.
 *
 * A container (a list, tuple or dict) is allocated with a GCHead in front
 * of it, as CPython allocates a PyGC_Head in front of every object whose
 * type has Py_TPFLAGS_HAVE_GC. The heads of the tracked containers are
 * linked in a circular list, gc_tracked. A container's type has two more
 * slots: traverse, which calls a function on each object it refers to,
 * and clear, which drops those references (a tuple has none: it cannot be
 * changed, and a cycle through it always has a list or a dict in it too).
 */
#ifndef MINIPY_GC_H
#define MINIPY_GC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "object.h"

typedef struct GCHead {
    struct GCHead *next, *prev; /* the list it is in; next NULL: not tracked */
    int64_t gc_refs;            /* during a collection: references from outside */
    bool collecting;            /* in the collection under way, not yet scanned */
    bool unreachable;           /* in the unreachable list, for now */
} GCHead;

#define AS_GC(o) ((GCHead *)(o) - 1)
#define FROM_GC(g) ((Object *)((g) + 1))

extern GCHead gc_tracked;       /* the list head; not an object */

/* An object of size bytes with a GCHead in front, not tracked yet; and
   freeing it, which the dealloc does after untracking it. */
Object *gc_alloc(size_t size);
void gc_free(Object *o);

void gc_track(Object *o);
void gc_untrack(Object *o);     /* if it is tracked */
bool gc_is_tracked(const Object *o);
bool is_gc(const Object *o);    /* its type has a traverse slot */

/* One collection: returns how many containers it found unreachable. */
int64_t gc_collect(void);

/* For --trace-collect: each step of a collection. op is borrowed; after
   GC_CLEARED it may have been freed: compare it, never read it. */
typedef enum {
    GC_BEGIN,       /* nothing done yet */
    GC_UPDATED,     /* update_refs(): every gc_refs set to the count */
    GC_SUBTRACTED,  /* subtract_refs() traversed op */
    GC_REACHABLE,   /* move_unreachable(): op has gc_refs > 0 and was traversed */
    GC_TENTATIVE,   /* move_unreachable(): op had gc_refs 0, moved to unreachable */
    GC_FOUND,       /* move_unreachable() done: n unreachable */
    GC_CLEARED,     /* delete_garbage() cleared op and gave back its reference */
    GC_KEPT,        /* ... and op is still alive: moved back to gc_tracked */
    GC_END          /* n found */
} GCStepKind;

typedef struct {
    GCStepKind kind;
    Object *op;
    GCHead *unreachable;        /* the unreachable list's head */
    int64_t n;
} GCStep;

extern void (*gc_hook)(const GCStep *step);

#endif

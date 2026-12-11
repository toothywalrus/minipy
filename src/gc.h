/* The cycle collector: finds the containers that only other containers
 * refer to, in rings that reference counting alone never frees, and
 * frees them. After CPython's Modules/gcmodule.c and Python/gc.c, with
 * its three generations.
 *
 * A container (a list, tuple or dict) is allocated with a GCHead in front
 * of it, as CPython allocates a PyGC_Head in front of every object whose
 * type has Py_TPFLAGS_HAVE_GC. The heads of the tracked containers are
 * linked in circular lists, one per generation: a container starts in
 * generation 0, and each collection it survives moves it one older, up
 * to generation 2. A container's type has two more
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

/* A generation: the list of its containers, and when to collect it, as
   CPython's struct gc_generation. Generation 0's count is the number of
   containers allocated less the number freed since it was last
   collected; an older generation's count is the number of collections of
   the generation below it since its own last one. A generation is
   collected when its count exceeds its threshold. */
#define NUM_GENERATIONS 3

typedef struct {
    GCHead head;                /* the list head; not an object */
    int64_t threshold;
    int64_t count;
} GCGeneration;

extern GCGeneration gc_generations[NUM_GENERATIONS];

/* What gc.isenabled() returns; gc.disable() stops the automatic
   collections, not gc.collect(). */
extern bool gc_enabled;

/* Set by gc_alloc() when generation 0's count passes its threshold; the
   evaluator then calls gc_collect_scheduled() before its next statement,
   where no half-made container can be in a list, as CPython runs its
   collection from the eval breaker between instructions. */
extern bool gc_scheduled;

/* Per generation, for --gc-stats: collections of it, containers they
   examined (in it and the younger ones, merged in), and unreachable ones
   found, as CPython's gc.get_stats() reports them as collections,
   candidates and collected. */
typedef struct {
    int64_t collections, examined, collected;
} GCStats;

extern GCStats gc_stats[NUM_GENERATIONS];

/* An object of size bytes with a GCHead in front, not tracked yet, which
   counts in generation 0; and freeing it, which the dealloc does after
   untracking it, and which takes 1 off generation 0's count. */
Object *gc_alloc(size_t size);
void gc_free(Object *o);

void gc_track(Object *o);       /* into generation 0 */
void gc_untrack(Object *o);     /* if it is tracked */
bool gc_is_tracked(const Object *o);
bool is_gc(const Object *o);    /* its type has a traverse slot */

/* A collection of generation, and of the younger ones with it: returns
   how many containers it found unreachable. gc_collect() is a collection
   of generation 2, every container. */
int64_t gc_collect_generation(int generation);
int64_t gc_collect(void);

/* The automatic collection gc_alloc() asked for, if it did: of the oldest
   generation whose count exceeds its threshold, as CPython's
   gc_select_generation() chooses it. */
void gc_collect_scheduled(void);

/* For --trace-collect: each step of a collection. op is borrowed; after
   GC_CLEARED it may have been freed: compare it, never read it. */
typedef enum {
    GC_BEGIN,       /* the younger generations have been merged into young;
                       nothing else done yet */
    GC_UPDATED,     /* update_refs(): every gc_refs set to the count */
    GC_SUBTRACTED,  /* subtract_refs() traversed op */
    GC_REACHABLE,   /* move_unreachable(): op has gc_refs > 0 and was traversed */
    GC_TENTATIVE,   /* move_unreachable(): op had gc_refs 0, moved to unreachable */
    GC_FOUND,       /* move_unreachable() done: n unreachable */
    GC_CLEARED,     /* delete_garbage() cleared op and gave back its reference */
    GC_KEPT,        /* ... and op is still alive: moved back to old */
    GC_END          /* n found; the survivors are in old */
} GCStepKind;

typedef struct {
    GCStepKind kind;
    Object *op;
    GCHead *unreachable;        /* the unreachable list's head */
    int64_t n;
    int generation;             /* the generation collected */
    bool automatic;             /* started by gc_collect_scheduled() */
    GCHead *young;              /* its list, with the younger ones merged in */
} GCStep;

extern void (*gc_hook)(const GCStep *step);

#endif

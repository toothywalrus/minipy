/* The cycle collector: see gc.h. A collection takes four passes over the
 * tracked containers, as CPython's deduce_unreachable() and
 * delete_garbage() in Python/gc.c:
 *
 *   update_refs       each container's gc_refs is set to its count
 *   subtract_refs     each container's references to other tracked
 *                     containers are taken off their gc_refs: what is left
 *                     is the number of references from outside the
 *                     containers, from C variables, the evaluator's
 *                     temporaries and the like
 *   move_unreachable  a container with gc_refs > 0 is reachable, and so is
 *                     everything it refers to; the rest is unreachable
 *   delete_garbage    each unreachable container's clear slot drops its
 *                     references, and the counts free the ring
 *
 * A collection looks at one generation and the younger ones, merged into
 * it; the containers that survive it move to the next older generation,
 * as in CPython's gc_collect_main(). A reference to them from an older
 * generation is not subtracted, since its container is not in the
 * collection, so it counts as a reference from outside.
 */
#include <stdio.h>
#include <stdlib.h>

#include "gc.h"

/* Empty lists, and CPython's thresholds, from GC_GENERATION_INIT in
   Include/internal/pycore_interp_structs.h. */
#define GEN(i, t) { .head = { &gc_generations[i].head, &gc_generations[i].head, 0, false, false }, \
                    .threshold = (t) }
GCGeneration gc_generations[NUM_GENERATIONS] = { GEN(0, 2000), GEN(1, 10), GEN(2, 10) };
bool gc_enabled = true, gc_scheduled;
GCStats gc_stats[NUM_GENERATIONS];
void (*gc_hook)(const GCStep *step);

/* For CPython's rule about full collections, in gc_select_generation():
   the containers that survived the last full collection, and those that
   have reached generation 2 since. */
static int64_t long_lived_total, long_lived_pending;

/* The collection under way, for the hook. */
static int collecting_generation;
static bool collecting_automatic;
static GCHead *collecting_young;

static void hook(GCStepKind kind, Object *op, GCHead *unreachable, int64_t n)
{
    if (gc_hook)
        gc_hook(&(GCStep){ .kind = kind, .op = op, .unreachable = unreachable, .n = n,
                           .generation = collecting_generation,
                           .automatic = collecting_automatic, .young = collecting_young });
}

/* As CPython's _PyObject_GC_Link(): one more container allocated. */
Object *gc_alloc(size_t size)
{
    GCHead *g = malloc(sizeof *g + size);
    if (!g) {
        perror("minipy");
        exit(2);
    }
    *g = (GCHead){ 0 };
    GCGeneration *gen0 = &gc_generations[0];
    gen0->count++;
    if (gen0->count > gen0->threshold && gc_enabled && gen0->threshold)
        gc_scheduled = true;
    return FROM_GC(g);
}

/* As CPython's PyObject_GC_Del(): one fewer. */
void gc_free(Object *o)
{
    if (gc_generations[0].count > 0)
        gc_generations[0].count--;
    free(AS_GC(o));
}

bool is_gc(const Object *o)
{
    return o->type->traverse != NULL;
}

bool gc_is_tracked(const Object *o)
{
    return AS_GC(o)->next != NULL;
}

/* ------------------------------------------------- the doubly linked lists */

static void gc_list_init(GCHead *head)
{
    head->next = head->prev = head;
}

static void gc_list_remove(GCHead *g)
{
    g->prev->next = g->next;
    g->next->prev = g->prev;
    g->next = g->prev = NULL;
}

static void gc_list_append(GCHead *g, GCHead *head)
{
    g->prev = head->prev;
    g->next = head;
    head->prev->next = g;
    head->prev = g;
}

static void gc_list_move(GCHead *g, GCHead *head)
{
    gc_list_remove(g);
    gc_list_append(g, head);
}

/* Every container of from goes to the end of to, in order; from is left
   empty. */
static void gc_list_merge(GCHead *from, GCHead *to)
{
    if (from->next == from)
        return;
    GCHead *first = from->next, *last = from->prev;
    last->next = to;
    first->prev = to->prev;
    to->prev->next = first;
    to->prev = last;
    from->next = from->prev = from;
}

static int64_t gc_list_size(const GCHead *head)
{
    int64_t n = 0;
    for (const GCHead *g = head->next; g != head; g = g->next)
        n++;
    return n;
}

void gc_track(Object *o)
{
    gc_list_append(AS_GC(o), &gc_generations[0].head);
}

void gc_untrack(Object *o)
{
    GCHead *g = AS_GC(o);
    if (g->next) {
        gc_list_remove(g);
        g->collecting = g->unreachable = false;
    }
}

/* ------------------------------------------------------------ the passes */

/* Returns how many containers it looked at, CPython's "candidates". */
static int64_t update_refs(GCHead *containers)
{
    int64_t n = 0;
    for (GCHead *g = containers->next; g != containers; g = g->next) {
        g->gc_refs = FROM_GC(g)->refcnt;
        g->collecting = true;
        n++;
    }
    return n;
}

/* Only a container in this collection has its gc_refs counted down: an
   untracked tuple's references come from elsewhere, and so does an int's,
   and so do a container's in an older generation, which this collection
   does not look at. */
static int visit_decref(Object *o, void *arg)
{
    (void)arg;
    if (is_gc(o) && AS_GC(o)->collecting)
        AS_GC(o)->gc_refs--;
    return 0;
}

static void subtract_refs(GCHead *containers)
{
    for (GCHead *g = containers->next; g != containers; g = g->next) {
        Object *o = FROM_GC(g);
        o->type->traverse(o, visit_decref, NULL);
        hook(GC_SUBTRACTED, o, NULL, 0);
    }
}

/* o is referred to by a container known to be reachable, so it is
   reachable too. If move_unreachable() has already moved it to the
   unreachable list, it goes back to the end of the young list, where the
   scan will come to it again; if the scan has not reached it yet, a
   gc_refs of 1 tells it so. A container already scanned is no longer
   collecting, and is left alone. */
static int visit_reachable(Object *o, void *arg)
{
    GCHead *young = arg;
    if (!is_gc(o) || !AS_GC(o)->collecting)
        return 0;
    GCHead *g = AS_GC(o);
    if (g->unreachable) {
        gc_list_move(g, young);
        g->unreachable = false;
        g->gc_refs = 1;
    } else if (g->gc_refs == 0) {
        g->gc_refs = 1;
    }
    return 0;
}

/* One pass over young (CPython's name for the generation it collects;
   here, every tracked container), in order. A container with gc_refs > 0 is
   reachable: its references are visited, which may move containers back
   from unreachable to the end of young, ahead of the scan. One with
   gc_refs 0 may be reachable only from a container further on, so it is
   moved to unreachable for now, and back again if one turns out to refer
   to it. When the scan reaches the end of young, what is left in
   unreachable is unreachable. */
static void move_unreachable(GCHead *young, GCHead *unreachable)
{
    GCHead *g = young->next;
    while (g != young) {
        GCHead *next;
        Object *o = FROM_GC(g);
        if (g->gc_refs > 0) {
            o->type->traverse(o, visit_reachable, young);
            g->collecting = false;
            next = g->next;     /* after the traverse, which may append to young */
            hook(GC_REACHABLE, o, unreachable, 0);
        } else {
            next = g->next;
            gc_list_move(g, unreachable);
            g->unreachable = true;
            hook(GC_TENTATIVE, o, unreachable, 0);
        }
        g = next;
    }
}

/* Each unreachable container in turn has its references dropped by its
   type's clear slot, holding a reference of its own meanwhile so that it
   is not freed in the middle of its own clear. Dropping the references
   frees what the ring held, and the ring's containers as their counts
   reach 0; each dealloc takes its container off the list. One still
   there after its turn, a tuple, which has no clear, or a container
   whose clear freed nothing, goes back to the tracked list: clearing a
   container after it in the ring may yet free it. */
static void delete_garbage(GCHead *collectable, GCHead *old)
{
    while (collectable->next != collectable) {
        GCHead *g = collectable->next;
        Object *o = FROM_GC(g);
        if (o->type->clear) {
            incref(o);
            o->type->clear(o);
            decref(o);
        }
        hook(GC_CLEARED, o, collectable, 0);
        if (collectable->next == g) {
            g->collecting = g->unreachable = false;
            gc_list_move(g, old);
            hook(GC_KEPT, o, collectable, 0);
        }
    }
}

/* CPython's gc_collect_main(), less what minipy's objects do not have:
   weak references, finalizers, gc.garbage. */
int64_t gc_collect_generation(int generation)
{
    /* the counts: one more collection of this generation for the next
       one up to count, and a fresh start for this one and the younger */
    if (generation + 1 < NUM_GENERATIONS)
        gc_generations[generation + 1].count++;
    for (int i = 0; i <= generation; i++)
        gc_generations[i].count = 0;
    /* the younger generations are collected with this one */
    for (int i = 0; i < generation; i++)
        gc_list_merge(&gc_generations[i].head, &gc_generations[generation].head);
    GCHead *young = &gc_generations[generation].head;
    GCHead *old = generation + 1 < NUM_GENERATIONS ? &gc_generations[generation + 1].head
                                                   : young;
    collecting_generation = generation;
    collecting_young = young;
    GCHead unreachable;
    gc_list_init(&unreachable);
    hook(GC_BEGIN, NULL, &unreachable, 0);
    int64_t examined = update_refs(young);
    hook(GC_UPDATED, NULL, &unreachable, 0);
    subtract_refs(young);
    move_unreachable(young, &unreachable);
    int64_t n = gc_list_size(&unreachable);
    hook(GC_FOUND, NULL, &unreachable, n);
    /* what is left in young survived: it moves up a generation */
    if (young != old) {
        if (generation == NUM_GENERATIONS - 2)
            long_lived_pending += gc_list_size(young);
        gc_list_merge(young, old);
    } else {
        long_lived_pending = 0;
        long_lived_total = gc_list_size(young);
    }
    collecting_young = old;
    delete_garbage(&unreachable, old);
    hook(GC_END, NULL, &unreachable, n);
    gc_stats[generation].collections++;
    gc_stats[generation].examined += examined;
    gc_stats[generation].collected += n;
    collecting_automatic = false;
    return n;
}

int64_t gc_collect(void)
{
    return gc_collect_generation(NUM_GENERATIONS - 1);
}

/* The oldest generation whose count exceeds its threshold, or -1. A
   collection of generation 2 is put off until the containers that have
   reached it since the last one are at least a quarter of those that
   survived the last one: each full collection looks at every container,
   so a program that keeps making containers it keeps would otherwise
   pay for them over and over (CPython's comment in gc_select_generation()
   tells the story). */
static int gc_select_generation(void)
{
    for (int i = NUM_GENERATIONS - 1; i >= 0; i--) {
        if (gc_generations[i].count > gc_generations[i].threshold) {
            if (i == NUM_GENERATIONS - 1 && long_lived_pending < long_lived_total / 4)
                continue;
            return i;
        }
    }
    return -1;
}

void gc_collect_scheduled(void)
{
    gc_scheduled = false;
    if (!gc_enabled)
        return;
    int generation = gc_select_generation();
    if (generation < 0)
        return;
    collecting_automatic = true;
    gc_collect_generation(generation);
}

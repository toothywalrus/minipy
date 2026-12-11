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
 */
#include <stdio.h>
#include <stdlib.h>

#include "gc.h"

GCHead gc_tracked = { &gc_tracked, &gc_tracked, 0, false, false };
void (*gc_hook)(const GCStep *step);

static void hook(GCStepKind kind, Object *op, GCHead *unreachable, int64_t n)
{
    if (gc_hook)
        gc_hook(&(GCStep){ .kind = kind, .op = op, .unreachable = unreachable, .n = n });
}

Object *gc_alloc(size_t size)
{
    GCHead *g = malloc(sizeof *g + size);
    if (!g) {
        perror("minipy");
        exit(2);
    }
    *g = (GCHead){ 0 };
    return FROM_GC(g);
}

void gc_free(Object *o)
{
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

void gc_track(Object *o)
{
    gc_list_append(AS_GC(o), &gc_tracked);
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

static void update_refs(GCHead *containers)
{
    for (GCHead *g = containers->next; g != containers; g = g->next) {
        g->gc_refs = FROM_GC(g)->refcnt;
        g->collecting = true;
    }
}

/* Only a container in this collection has its gc_refs counted down: an
   untracked tuple's references come from elsewhere, and so does an int's. */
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

int64_t gc_collect(void)
{
    GCHead unreachable;
    gc_list_init(&unreachable);
    hook(GC_BEGIN, NULL, &unreachable, 0);
    update_refs(&gc_tracked);
    hook(GC_UPDATED, NULL, &unreachable, 0);
    subtract_refs(&gc_tracked);
    move_unreachable(&gc_tracked, &unreachable);
    int64_t n = 0;
    for (GCHead *g = unreachable.next; g != &unreachable; g = g->next)
        n++;
    hook(GC_FOUND, NULL, &unreachable, n);
    delete_garbage(&unreachable, &gc_tracked);
    hook(GC_END, NULL, &unreachable, n);
    return n;
}

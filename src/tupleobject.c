/* The tuple type: a fixed array of item pointers in one block with the
 * header, as CPython's Objects/tupleobject.c. A tuple never changes size,
 * so it needs no room to grow and no separate array: it is allocated with
 * exactly as many item pointers as it holds. Its items never change
 * either, so its hash, like a str's, is computed once and kept.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gc.h"
#include "object.h"

static TupleObject *as_tuple(const Object *o)
{
    return (TupleObject *)o;
}

static TupleObject *tuple_alloc(int64_t n)
{
    TupleObject *t = (TupleObject *)gc_alloc(sizeof *t + (size_t)n * sizeof(Object *));
    object_made(&t->base, &Tuple_Type);
    t->size = n;
    t->hash = -1;
    return t;
}

/* A tuple is tracked only if one of its items is a container, as
   CPython's PyTuple_Pack() and the like decide with maybe_tracked(): a
   tuple of ints and strs can never be part of a cycle. Its items are all
   in place by now, and never change. */
static Object *tuple_done(TupleObject *t)
{
    for (int64_t i = 0; i < t->size; i++)
        if (is_gc(t->items[i])) {
            gc_track(&t->base);
            break;
        }
    if (object_hook)
        object_hook(&t->base, true);
    if (list_hook)
        list_hook(&(ListStep){ .kind = TUPLE_MADE, .list = &t->base });
    return &t->base;
}

Object *tuple_from(Object **items, int64_t n)
{
    TupleObject *t = tuple_alloc(n);
    if (n)
        memcpy(t->items, items, (size_t)n * sizeof *items);
    return tuple_done(t);
}

static void tuple_dealloc(Object *self)
{
    if (object_hook)
        object_hook(self, false);
    gc_untrack(self);
    for (int64_t i = as_tuple(self)->size; i-- > 0;)
        decref(as_tuple(self)->items[i]);
    object_freed(self);
    gc_free(self);
}

static int tuple_traverse(Object *self, VisitFunc visit, void *arg)
{
    for (int64_t i = as_tuple(self)->size; i-- > 0;)
        visit(as_tuple(self)->items[i], arg);
    return 0;
}

static char *tuple_repr(Object *self)
{
    return items_repr(self, as_tuple(self)->items, as_tuple(self)->size, "(", ")", true);
}

/* CPython's tuple_hash(): a simplified xxHash over the items' hashes,
   then the length mixed in; kept in the tuple once computed. A tuple
   holding an unhashable item is unhashable. */
#define XXPRIME_1 ((uint64_t)11400714785074694791ULL)
#define XXPRIME_2 ((uint64_t)14029467366897019727ULL)
#define XXPRIME_5 ((uint64_t)2870177450012600261ULL)
#define XXROTATE(x) ((x << 31) | (x >> 33))     /* rotate left 31 bits */

static int64_t tuple_hash(Object *self)
{
    TupleObject *t = as_tuple(self);
    if (t->hash != -1)
        return t->hash;
    uint64_t acc = XXPRIME_5;
    for (int64_t i = 0; i < t->size; i++) {
        int64_t h = object_hash(t->items[i]);
        if (h == -1)
            return -1;
        acc += (uint64_t)h * XXPRIME_2;
        acc = XXROTATE(acc);
        acc *= XXPRIME_1;
    }
    acc += (uint64_t)t->size ^ (XXPRIME_5 ^ 3527539UL);
    if (acc == (uint64_t)-1)
        acc = 1546275796;
    t->hash = (int64_t)acc;
    return t->hash;
}

static Object *tuple_richcompare(Object *v, Object *w, CmpOp op)
{
    if (!is_tuple(w))
        return incref(NotImplemented);
    return items_compare(as_tuple(v)->items, as_tuple(v)->size, as_tuple(w)->items,
                         as_tuple(w)->size, op);
}

static int64_t tuple_length(Object *self)
{
    return as_tuple(self)->size;
}

/* a + b. An empty operand gives the other one back, as in CPython. */
static Object *tuple_concat(Object *a, Object *b)
{
    if (!is_tuple(b)) {
        err_format("TypeError: can only concatenate tuple (not \"%s\") to tuple",
                   b->type->name);
        return NULL;
    }
    int64_t na = as_tuple(a)->size, nb = as_tuple(b)->size;
    if (nb == 0)
        return incref(a);
    if (na == 0)
        return incref(b);
    TupleObject *t = tuple_alloc(na + nb);
    for (int64_t i = 0; i < na; i++)
        t->items[i] = incref(as_tuple(a)->items[i]);
    for (int64_t i = 0; i < nb; i++)
        t->items[na + i] = incref(as_tuple(b)->items[i]);
    return tuple_done(t);
}

static Object *tuple_repeat(Object *a, int64_t n)
{
    int64_t len = as_tuple(a)->size;
    if (len == 0 || n == 1)
        return incref(a);
    if (n <= 0)
        return tuple_done(tuple_alloc(0));
    if (len > INT64_MAX / n || len * n > INT64_MAX / (int64_t)sizeof(Object *)) {
        err_format("MemoryError");
        return NULL;
    }
    TupleObject *t = tuple_alloc(len * n);
    for (int64_t k = 0; k < n; k++)
        for (int64_t i = 0; i < len; i++)
            t->items[k * len + i] = incref(as_tuple(a)->items[i]);
    return tuple_done(t);
}

static Object *tuple_subscript(Object *self, Object *key)
{
    int64_t i, n = as_tuple(self)->size;
    if (!is_int(key)) {
        err_format("TypeError: tuple indices must be integers or slices, not %s",
                   key->type->name);
        return NULL;
    }
    if (!index_value(key, &i, "IndexError"))
        return NULL;
    if (i < 0)
        i += n;
    if (i < 0 || i >= n) {
        err_format("IndexError: tuple index out of range");
        return NULL;
    }
    return incref(as_tuple(self)->items[i]);
}

static int tuple_contains(Object *self, Object *item)
{
    return items_contain(as_tuple(self)->items, as_tuple(self)->size, item);
}

static SequenceMethods tuple_as_sequence = {
    .sq_length = tuple_length,
    .sq_concat = tuple_concat,
    .sq_repeat = tuple_repeat,
    .sq_contains = tuple_contains,
};

TypeObject Tuple_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "tuple",
    .dealloc = tuple_dealloc, .repr_alloc = tuple_repr,
    .as_sequence = &tuple_as_sequence, .subscript = tuple_subscript,
    .richcompare = tuple_richcompare, .hash = tuple_hash,
    .traverse = tuple_traverse,         /* no clear: a tuple cannot change */
};

#define SLOT(f) { (void (*)(void))f, #f }
const SlotName tuple_slot_names[] = {
    SLOT(tuple_dealloc), SLOT(tuple_repr), SLOT(tuple_hash), SLOT(tuple_richcompare),
    SLOT(tuple_length), SLOT(tuple_concat), SLOT(tuple_repeat), SLOT(tuple_subscript),
    SLOT(tuple_contains), SLOT(tuple_traverse), { NULL, NULL }
};

/* The list type: a growable array of item pointers, as CPython's
 * Objects/listobject.c. The list object holds the size, the room, and a
 * pointer to the array, which lives in a block of its own so that it can
 * be reallocated while the object stays where it is: every name for the
 * list keeps pointing at the same object.
 *
 * Appending one item at a time would call realloc() for every item if the
 * array were always exactly full. list_resize() makes room for about an
 * eighth more than asked whenever it must grow, so a run of appends calls
 * realloc() only now and then, and costs a constant time per append on
 * average.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gc.h"
#include "object.h"

void (*list_hook)(const ListStep *step);

static void list_step(ListStep s)
{
    if (list_hook)
        list_hook(&s);
}

static ListObject *as_list(const Object *o)
{
    return (ListObject *)o;
}

/* An empty list with room for exactly n items. */
static ListObject *list_alloc(int64_t n)
{
    ListObject *l = (ListObject *)gc_alloc(sizeof *l);
    Object **items = n ? malloc((size_t)n * sizeof *items) : NULL;
    if (n && !items) {
        perror("minipy");
        exit(2);
    }
    object_made(&l->base, &List_Type);
    l->size = 0;
    l->allocated = n;
    l->items = items;
    gc_track(&l->base);         /* every list, from the start, as in CPython */
    return l;
}

static Object *list_done(ListObject *l)
{
    if (object_hook)
        object_hook(&l->base, true);
    list_step((ListStep){ .kind = LIST_MADE, .list = &l->base });
    return &l->base;
}

Object *list_from(Object **items, int64_t n)
{
    ListObject *l = list_alloc(n);
    if (n)
        memcpy(l->items, items, (size_t)n * sizeof *items);
    l->size = n;
    return list_done(l);
}

/* Lists of 32 items or fewer are not shrunk: CPython 3.15.2 found the
   realloc() cost more than the memory it gives back (gh-158592). */
#define LIST_SMALL_ALLOCATED 32

/* Make room for newsize items and set the size to newsize, as CPython's
   list_resize() and py_list_resize(): nothing to do if the room is
   enough and not more than twice what is needed (or the list is small);
   otherwise realloc() the array to newsize + newsize / 8 + 6, rounded
   down to a multiple of 4, unless that is further from newsize than the
   growth itself, in which case newsize rounded up to a multiple of 4.
   0 or -1 with a MemoryError. */
static int list_resize(ListObject *self, int64_t newsize)
{
    int64_t allocated = self->allocated, old_size = self->size;
    if (allocated >= newsize &&
        (newsize >= (allocated >> 1) || allocated <= LIST_SMALL_ALLOCATED)) {
        self->size = newsize;
        list_step((ListStep){ .kind = LIST_RESIZE, .list = &self->base, .newsize = newsize,
                              .old_size = old_size, .old_allocated = allocated });
        return 0;
    }
    uint64_t new_allocated = ((uint64_t)newsize + (uint64_t)(newsize >> 3) + 6) & ~(uint64_t)3;
    if (newsize - self->size > (int64_t)(new_allocated - (uint64_t)newsize))
        new_allocated = ((uint64_t)newsize + 3) & ~(uint64_t)3;
    if (newsize == 0)
        new_allocated = 0;
    Object **items = NULL;
    if (new_allocated <= (uint64_t)INT64_MAX / sizeof(Object *))
        items = realloc(self->items, new_allocated * sizeof(Object *));
    if (!items && new_allocated) {
        if (newsize < allocated) {      /* shrinking cannot fail */
            self->size = newsize;
            return 0;
        }
        err_format("MemoryError");
        return -1;
    }
    self->items = items;
    self->size = newsize;
    self->allocated = (int64_t)new_allocated;
    list_step((ListStep){ .kind = LIST_RESIZE, .list = &self->base, .newsize = newsize,
                          .old_size = old_size, .old_allocated = allocated,
                          .realloced = true });
    return 0;
}

/* Drop every item and the array, as CPython's list_clear(). */
static void list_clear(ListObject *self)
{
    Object **items = self->items;
    int64_t n = self->size;
    self->items = NULL;
    self->size = self->allocated = 0;
    while (n-- > 0)
        decref(items[n]);
    free(items);
}

static void list_dealloc(Object *self)
{
    if (object_hook)
        object_hook(self, false);
    gc_untrack(self);
    list_clear(as_list(self));
    object_freed(self);
    gc_free(self);
}

static int list_traverse(Object *self, VisitFunc visit, void *arg)
{
    for (int64_t i = as_list(self)->size; i-- > 0;)
        visit(as_list(self)->items[i], arg);
    return 0;
}

static int list_gc_clear(Object *self)
{
    list_clear(as_list(self));
    return 0;
}

/* ------------------------------------------------------------- repr() */

/* The lists and tuples whose repr is being made, innermost last, as
   CPython's Py_ReprEnter() keeps them: a list that contains itself is
   shown as [...] where it comes round again, instead of forever. */
static const Object **repr_stack;
static int repr_depth, repr_room;

bool repr_enter(const Object *o)
{
    for (int i = 0; i < repr_depth; i++)
        if (repr_stack[i] == o)
            return false;
    if (repr_depth == repr_room) {
        repr_room = repr_room ? 2 * repr_room : 16;
        repr_stack = realloc(repr_stack, (size_t)repr_room * sizeof *repr_stack);
        if (!repr_stack) {
            perror("minipy");
            exit(2);
        }
    }
    repr_stack[repr_depth++] = o;
    return true;
}

void repr_leave(void)
{
    if (--repr_depth == 0) {
        free(repr_stack);
        repr_stack = NULL;
        repr_room = 0;
    }
}

char *items_repr(Object *self, Object **items, int64_t n, const char *open,
                 const char *close, bool one_comma)
{
    size_t len = 0, room = 64;
    char *out = malloc(room);
    if (!out) {
        perror("minipy");
        exit(2);
    }
    if (!repr_enter(self)) {
        snprintf(out, room, "%s...%s", open, close);
        return out;
    }
    len = (size_t)snprintf(out, room, "%s", open);
    for (int64_t i = 0; i < n; i++) {
        char *r = object_repr_alloc(items[i]);
        if (!r) {
            free(out);
            repr_leave();
            return NULL;
        }
        size_t need = len + strlen(r) + 8;
        if (need > room) {
            while (room < need)
                room *= 2;
            out = realloc(out, room);
            if (!out) {
                perror("minipy");
                exit(2);
            }
        }
        len += (size_t)snprintf(out + len, room - len, "%s%s", i ? ", " : "", r);
        free(r);
    }
    snprintf(out + len, room - len, "%s%s", one_comma && n == 1 ? "," : "", close);
    repr_leave();
    return out;
}

static char *list_repr(Object *self)
{
    return items_repr(self, as_list(self)->items, as_list(self)->size, "[", "]", false);
}

/* --------------------------------------------------------- comparison */

/* v == w as a C bool, with an item always equal to itself, as CPython's
   PyObject_RichCompareBool(): 1, 0, or -1 with an error set. */
static int equal_items(Object *v, Object *w)
{
    if (v == w)
        return 1;
    Object *r = rich_compare(v, w, CMP_EQ);
    if (!r)
        return -1;
    int t = is_true(r);
    decref(r);
    return t;
}

/* CPython's list_richcompare_impl(), on two arrays. */
Object *items_compare(Object **a, int64_t na, Object **b, int64_t nb, CmpOp op)
{
    if (na != nb && (op == CMP_EQ || op == CMP_NE))
        return bool_from(op == CMP_NE);
    int64_t i;
    for (i = 0; i < na && i < nb; i++) {
        int k = equal_items(a[i], b[i]);
        if (k < 0)
            return NULL;
        if (!k)
            break;
    }
    if (i >= na || i >= nb) {
        switch (op) {
        case CMP_LT: return bool_from(na < nb);
        case CMP_LE: return bool_from(na <= nb);
        case CMP_EQ: return bool_from(na == nb);
        case CMP_NE: return bool_from(na != nb);
        case CMP_GT: return bool_from(na > nb);
        default: return bool_from(na >= nb);
        }
    }
    if (op == CMP_EQ)
        return bool_from(false);
    if (op == CMP_NE)
        return bool_from(true);
    Object *x = incref(a[i]), *y = incref(b[i]);
    Object *r = rich_compare(x, y, op);
    decref(x);
    decref(y);
    return r;
}

static Object *list_richcompare(Object *v, Object *w, CmpOp op)
{
    if (!is_list(w))
        return incref(NotImplemented);
    return items_compare(as_list(v)->items, as_list(v)->size, as_list(w)->items,
                         as_list(w)->size, op);
}

/* ----------------------------------------------------------- sequence */

static int64_t list_length(Object *self)
{
    return as_list(self)->size;
}

/* a + b: a new list of exactly the room it needs. */
static Object *list_concat(Object *a, Object *b)
{
    if (!is_list(b)) {
        err_format("TypeError: can only concatenate list (not \"%s\") to list", b->type->name);
        return NULL;
    }
    int64_t na = as_list(a)->size, nb = as_list(b)->size;
    ListObject *r = list_alloc(na + nb);
    for (int64_t i = 0; i < na; i++)
        r->items[i] = incref(as_list(a)->items[i]);
    for (int64_t i = 0; i < nb; i++)
        r->items[na + i] = incref(as_list(b)->items[i]);
    r->size = na + nb;
    return list_done(r);
}

static Object *list_repeat(Object *a, int64_t n)
{
    int64_t len = as_list(a)->size;
    if (len == 0 || n <= 0)
        return list_done(list_alloc(0));
    if (len > INT64_MAX / n || len * n > INT64_MAX / (int64_t)sizeof(Object *)) {
        err_format("MemoryError");
        return NULL;
    }
    ListObject *r = list_alloc(len * n);
    for (int64_t k = 0; k < n; k++)
        for (int64_t i = 0; i < len; i++)
            r->items[k * len + i] = incref(as_list(a)->items[i]);
    r->size = len * n;
    return list_done(r);
}

Object **items_of(Object *o, int64_t *n)
{
    Object **items;
    if (is_list(o) || is_tuple(o)) {
        *n = is_list(o) ? as_list(o)->size : ((TupleObject *)o)->size;
        Object **src = is_list(o) ? as_list(o)->items : ((TupleObject *)o)->items;
        items = malloc((size_t)(*n ? *n : 1) * sizeof *items);
        if (!items) {
            perror("minipy");
            exit(2);
        }
        for (int64_t i = 0; i < *n; i++)
            items[i] = incref(src[i]);
        return items;
    }
    if (is_str(o)) {
        *n = object_length(o);
        items = malloc((size_t)(*n ? *n : 1) * sizeof *items);
        if (!items) {
            perror("minipy");
            exit(2);
        }
        for (int64_t i = 0; i < *n; i++) {
            Object *key = int_new(i);
            items[i] = object_getitem(o, key);
            decref(key);
        }
        return items;
    }
    err_format("TypeError: '%s' object is not iterable", o->type->name);
    return NULL;
}

/* xs += other: other's items appended to xs itself, as CPython's
   list_extend(): an empty list gets exactly the room it needs, rounded up
   to an even number, and any other goes through list_resize(). */
static Object *list_inplace_concat(Object *self, Object *other)
{
    ListObject *l = as_list(self);
    int64_t n, m = l->size;
    Object **src = items_of(other, &n);
    if (!src)
        return NULL;
    if (n > 0) {
        if (l->items == NULL) {
            int64_t room = (n + 1) & ~(int64_t)1;
            l->items = malloc((size_t)room * sizeof(Object *));
            if (!l->items) {
                perror("minipy");
                exit(2);
            }
            l->allocated = room;
            l->size = n;
            list_step((ListStep){ .kind = LIST_RESIZE, .list = self, .newsize = n,
                                  .old_size = 0, .old_allocated = 0, .realloced = true,
                                  .exact = true });
        } else if (list_resize(l, m + n) < 0) {
            for (int64_t i = 0; i < n; i++)
                decref(src[i]);
            free(src);
            return NULL;
        }
        memcpy(l->items + m, src, (size_t)n * sizeof *src);
    }
    free(src);
    return incref(self);
}

/* xs *= n: xs itself, n times over, as CPython's list_inplace_repeat(). */
static Object *list_inplace_repeat(Object *self, int64_t n)
{
    ListObject *l = as_list(self);
    int64_t len = l->size;
    if (len == 0 || n == 1)
        return incref(self);
    if (n < 1) {
        list_clear(l);
        return incref(self);
    }
    if (len > INT64_MAX / n || len * n > INT64_MAX / (int64_t)sizeof(Object *)) {
        err_format("MemoryError");
        return NULL;
    }
    if (list_resize(l, len * n) < 0)
        return NULL;
    for (int64_t k = 1; k < n; k++)
        for (int64_t i = 0; i < len; i++)
            l->items[k * len + i] = incref(l->items[i]);
    return incref(self);
}

/* The index key means in a list of size n, or false with an error set. */
static bool list_index(Object *key, int64_t n, int64_t *i, const char *range_error)
{
    if (!is_int(key)) {
        err_format("TypeError: list indices must be integers or slices, not %s",
                   key->type->name);
        return false;
    }
    if (!index_value(key, i, "IndexError"))
        return false;
    if (*i < 0)
        *i += n;
    if (*i < 0 || *i >= n) {
        err_format("IndexError: %s", range_error);
        return false;
    }
    return true;
}

static Object *list_subscript(Object *self, Object *key)
{
    int64_t i;
    if (!list_index(key, as_list(self)->size, &i, "list index out of range"))
        return NULL;
    return incref(as_list(self)->items[i]);
}

/* xs[i] = v: the new item in, then the old one given back, which may free
   it, as CPython's list_ass_item() does. With value NULL, del xs[i]: the
   items after it move down a slot and list_resize() takes one off the
   size, which may shrink the array. */
static int list_ass_subscript(Object *self, Object *key, Object *value)
{
    int64_t i;
    ListObject *l = as_list(self);
    if (!list_index(key, l->size, &i, "list assignment index out of range"))
        return -1;
    Object *old = l->items[i];
    if (value) {
        l->items[i] = incref(value);
    } else {
        memmove(l->items + i, l->items + i + 1, (size_t)(l->size - 1 - i) * sizeof(Object *));
        list_resize(l, l->size - 1);    /* shrinking cannot fail */
    }
    decref(old);
    return 0;
}

/* item in xs: an item equal to it, or the item itself, as CPython's
   list_contains(), which compares each item with it in order. */
int items_contain(Object **items, int64_t n, Object *item)
{
    for (int64_t i = 0; i < n; i++) {
        Object *x = incref(items[i]);
        int cmp = equal_items(x, item);
        decref(x);
        if (cmp != 0)
            return cmp;
    }
    return 0;
}

static int list_contains(Object *self, Object *item)
{
    return items_contain(as_list(self)->items, as_list(self)->size, item);
}

/* --------------------------------------------------------- the methods */

Object *list_append(Object *list, Object *v)
{
    ListObject *l = as_list(list);
    int64_t n = l->size;
    if (list_resize(l, n + 1) < 0)
        return NULL;
    l->items[n] = incref(v);
    list_step((ListStep){ .kind = LIST_APPENDED, .list = list, .index = n });
    return incref(None);
}

/* CPython's list_pop_impl(): the last item, or the one at index, with
   the items after it moved down. Taking the only item clears the list,
   array and all. */
Object *list_pop(Object *list, bool has_index, Object *index)
{
    ListObject *l = as_list(list);
    int64_t i = -1;
    if (has_index) {
        if (!is_int(index)) {
            err_format("TypeError: '%s' object cannot be interpreted as an integer",
                       index->type->name);
            return NULL;
        }
        if (!int_as_int64(index, &i)) {
            err_format("OverflowError: Python int too large to convert to C ssize_t");
            return NULL;
        }
    }
    if (l->size == 0) {
        err_format("IndexError: pop from empty list");
        return NULL;
    }
    if (i < 0)
        i += l->size;
    if (i < 0 || i >= l->size) {
        err_format("IndexError: pop index out of range");
        return NULL;
    }
    Object *v = l->items[i];
    list_step((ListStep){ .kind = LIST_POPPED, .list = list, .index = i });
    if (l->size == 1) {
        int64_t allocated = l->allocated;
        incref(v);              /* list_clear() gives back the list's reference */
        list_clear(l);
        list_step((ListStep){ .kind = LIST_RESIZE, .list = list, .newsize = 0, .old_size = 1,
                              .old_allocated = allocated, .realloced = true });
        return v;
    }
    memmove(l->items + i, l->items + i + 1, (size_t)(l->size - 1 - i) * sizeof(Object *));
    list_resize(l, l->size - 1);        /* shrinking cannot fail */
    return v;
}

static SequenceMethods list_as_sequence = {
    .sq_length = list_length,
    .sq_concat = list_concat,
    .sq_repeat = list_repeat,
    .sq_inplace_concat = list_inplace_concat,
    .sq_inplace_repeat = list_inplace_repeat,
    .sq_contains = list_contains,
};

TypeObject List_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "list",
    .dealloc = list_dealloc, .repr_alloc = list_repr,
    .as_sequence = &list_as_sequence, .subscript = list_subscript,
    .ass_subscript = list_ass_subscript, .richcompare = list_richcompare,
    .traverse = list_traverse, .clear = list_gc_clear,
};

#define SLOT(f) { (void (*)(void))f, #f }
const SlotName list_slot_names[] = {
    SLOT(list_dealloc), SLOT(list_repr), SLOT(list_length), SLOT(list_concat),
    SLOT(list_repeat), SLOT(list_inplace_concat), SLOT(list_inplace_repeat),
    SLOT(list_subscript), SLOT(list_ass_subscript), SLOT(list_richcompare), SLOT(list_contains),
    SLOT(list_traverse), SLOT(list_gc_clear),
    { NULL, NULL }
};

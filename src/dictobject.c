/* The dict type: a hash table that remembers the order its keys were
 * added, laid out as CPython's Objects/dictobject.c has laid out a dict
 * since 3.6.
 *
 * A dict keeps two arrays. The entries hold (hash, key, value) in the
 * order the keys arrived; iterating the dict, printing it or comparing it
 * walks them in that order. The index table is the hash table proper: a
 * power-of-two number of small integers, each the number of an entry or
 * "empty". To find a key, take its hash, look at slot hash & mask, and
 * follow the probe sequence until a slot names an entry with that key or
 * a slot is empty. Keeping the table separate costs one indirection, and
 * buys order, and memory: a slot is one byte for a table of up to 128,
 * where a table of entries would spend 24 bytes on every empty place.
 *
 * Deleting a key cannot empty its slot: a lookup for another key whose
 * probe sequence passed through that slot would stop there and miss. The
 * slot becomes DKIX_DUMMY instead, which lookups step over, and the entry
 * stays in the array with its key and value cleared. Neither is reused;
 * the next resize copies only the live entries and drops the dummies.
 *
 * minipy has only CPython's general layout. CPython also has one for
 * dicts whose keys are all strs (entries of key and value, no hash) and
 * split tables for instance attributes; see the lesson.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gc.h"
#include "object.h"

void (*dict_hook)(const DictStep *step);

static void dict_step(const DictStep *st)
{
    if (dict_hook)
        dict_hook(st);
}

static DictObject *as_dict(const Object *o)
{
    return (DictObject *)o;
}

/* CPython's PyDict_MINSIZE, PERTURB_SHIFT and USABLE_FRACTION. */
#define DICT_LOG_MINSIZE 3
#define DICT_MINSIZE 8
#define PERTURB_SHIFT 5
#define USABLE_FRACTION(n) (((n) << 1) / 3)

/* ------------------------------------------------------- the index table */

/* Slot i of the table, in the width the table's size calls for: one byte
   while every entry number fits in a signed byte, then two, four, eight,
   as CPython's dictkeys_get_index(). */
static int64_t get_index(const DictKeys *k, size_t i)
{
    if (k->log2_size < 8)
        return ((const int8_t *)k->indices)[i];
    if (k->log2_size < 16)
        return ((const int16_t *)k->indices)[i];
    if (k->log2_size < 32)
        return ((const int32_t *)k->indices)[i];
    return ((const int64_t *)k->indices)[i];
}

static void set_index(DictKeys *k, size_t i, int64_t ix)
{
    if (k->log2_size < 8)
        ((int8_t *)k->indices)[i] = (int8_t)ix;
    else if (k->log2_size < 16)
        ((int16_t *)k->indices)[i] = (int16_t)ix;
    else if (k->log2_size < 32)
        ((int32_t *)k->indices)[i] = (int32_t)ix;
    else
        ((int64_t *)k->indices)[i] = ix;
}

int64_t dict_slot(const DictKeys *k, size_t i)
{
    return get_index(k, i);
}

/* A keys object with a table of 1 << log2_size slots, all DKIX_EMPTY, and
   room for two thirds as many entries, as CPython's new_keys_object(). */
static DictKeys *new_keys(int log2_size)
{
    int log2_bytes = log2_size < 8 ? log2_size
                   : log2_size < 16 ? log2_size + 1
                   : log2_size < 32 ? log2_size + 2 : log2_size + 3;
    int64_t usable = USABLE_FRACTION((int64_t)1 << log2_size);
    DictKeys *k = malloc(sizeof *k + ((size_t)1 << log2_bytes) + (size_t)usable * sizeof(DictEntry));
    if (!k) {
        perror("minipy");
        exit(2);
    }
    k->log2_size = (uint8_t)log2_size;
    k->log2_index_bytes = (uint8_t)log2_bytes;
    k->usable = usable;
    k->nentries = 0;
    memset(k->indices, 0xff, (size_t)1 << log2_bytes);     /* -1 in every width */
    memset(dict_entries(k), 0, (size_t)usable * sizeof(DictEntry));
    return k;
}

/* The smallest table of at least minsize slots, and of at least 8, as
   CPython's calculate_log2_keysize(). */
static int log2_keysize(int64_t minsize)
{
    int log2 = DICT_LOG_MINSIZE;
    while (((int64_t)1 << log2) < minsize)
        log2++;
    return log2;
}

/* A table with room for n entries, as CPython's estimate_log2_keysize(). */
static int estimate_log2_keysize(int64_t n)
{
    return log2_keysize((n * 3 + 1) / 2);
}

/* ------------------------------------------------------------- lookup */

static void probe(DictStep *st, size_t slot, int64_t held)
{
    if (st->nprobes < DICT_PROBES) {
        st->slots[st->nprobes] = (int64_t)slot;
        st->held[st->nprobes] = held;
    }
    st->last_held = held;
    st->nprobes++;
}

/* v == w as a C int, an object always equal to itself, as CPython's
   PyObject_RichCompareBool(): 1, 0, or -1 with an error set. */
static int equal(Object *v, Object *w)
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

/* The entry holding key, or DKIX_EMPTY, or DKIX_ERROR if a comparison
   failed; st->slot is the last slot looked at. The probe sequence is
   CPython's (do_lookup() and the comment above PERTURB_SHIFT): start at
   hash & mask, then i = 5 * i + 1 + perturb, where perturb starts as the
   hash and loses its low 5 bits at each step, so every bit of the hash
   gets to choose the path before the sequence settles into 5 * i + 1,
   which visits every slot. */
static int64_t lookup(DictObject *d, Object *key, int64_t hash, DictStep *st)
{
    DictKeys *k = d->keys;
    if (!k)
        return DKIX_EMPTY;
    size_t mask = ((size_t)1 << k->log2_size) - 1;
    size_t perturb = (size_t)hash;
    size_t i = (size_t)hash & mask;
    for (;;) {
        int64_t ix = get_index(k, i);
        probe(st, i, ix);
        st->slot = (int64_t)i;
        if (ix >= 0) {
            DictEntry *ep = &dict_entries(k)[ix];
            if (ep->key == key)
                return ix;
            if (ep->hash == hash) {
                /* The comparison gets its own reference to the stored key,
                   as CPython's compare_generic() takes one. */
                Object *startkey = incref(ep->key);
                int cmp = equal(startkey, key);
                decref(startkey);
                if (cmp < 0)
                    return DKIX_ERROR;
                if (cmp)
                    return ix;
            }
        } else if (ix == DKIX_EMPTY) {
            return DKIX_EMPTY;
        }
        perturb >>= PERTURB_SHIFT;
        i = mask & (i * 5 + perturb + 1);
    }
}

/* The first slot on hash's probe sequence that names no entry, empty or
   dummy, for a key known not to be in the table: CPython's
   find_empty_slot(). A deleted key's slot can be taken this way. */
static size_t find_empty_slot(DictKeys *k, int64_t hash, DictStep *st)
{
    size_t mask = ((size_t)1 << k->log2_size) - 1;
    size_t i = (size_t)hash & mask;
    int64_t ix = get_index(k, i);
    probe(st, i, ix);
    for (size_t perturb = (size_t)hash; ix >= 0;) {
        perturb >>= PERTURB_SHIFT;
        i = mask & (i * 5 + perturb + 1);
        ix = get_index(k, i);
        probe(st, i, ix);
    }
    return i;
}

/* The key's hash, or -1 with CPython's error for a key that cannot be in
   a dict: dict_unhashable_type() wraps the TypeError hash() raised. */
static int64_t key_hash(Object *key)
{
    int64_t h = object_hash(key);
    if (h != -1)
        return h;
    char msg[300];
    snprintf(msg, sizeof msg, "%s", err_take());
    const char *te = "TypeError: ";
    if (strncmp(msg, te, strlen(te)) == 0)
        err_format("TypeError: cannot use '%s' as a dict key (%s)", key->type->name,
                   msg + strlen(te));
    else
        err_format("%s", msg);
    return -1;
}

/* KeyError, with the key's repr as the message, as CPython's
   _PyErr_SetKeyError(). */
static void key_error(Object *key)
{
    char *r = object_repr_alloc(key);
    if (!r)
        return;                 /* the repr's own error stands */
    err_format("KeyError: %s", r);
    free(r);
}

/* ---------------------------------------------------------- the dict */

static DictObject *dict_alloc(void)
{
    DictObject *d = (DictObject *)gc_alloc(sizeof *d);
    object_made(&d->base, &Dict_Type);
    d->used = 0;
    d->keys = NULL;
    gc_track(&d->base);         /* every dict, from the start, as CPython 3.14 on */
    if (object_hook)
        object_hook(&d->base, true);
    return d;
}

Object *dict_new(void)
{
    DictObject *d = dict_alloc();
    dict_step(&(DictStep){ .kind = DICT_MADE, .dict = &d->base });
    return &d->base;
}

/* Rebuild the table with 1 << log2_size slots: the live entries copied in
   order, the deleted ones dropped, and each entry's slot found again
   from its hash. CPython's dictresize(). */
static void resize(DictObject *d, int log2_size)
{
    DictKeys *old = d->keys, *k = new_keys(log2_size);
    DictEntry *to = dict_entries(k);
    int64_t n = 0;
    if (old) {
        DictEntry *from = dict_entries(old);
        for (int64_t i = 0; i < old->nentries; i++)
            if (from[i].key)
                to[n++] = from[i];
    }
    size_t mask = ((size_t)1 << log2_size) - 1;
    for (int64_t ix = 0; ix < n; ix++) {
        size_t i = (size_t)to[ix].hash & mask;
        for (size_t perturb = (size_t)to[ix].hash; get_index(k, i) != DKIX_EMPTY;) {
            perturb >>= PERTURB_SHIFT;
            i = mask & (i * 5 + perturb + 1);
        }
        set_index(k, i, ix);
    }
    k->usable -= n;
    k->nentries = n;
    d->keys = k;
    dict_step(&(DictStep){ .kind = DICT_RESIZE, .dict = &d->base, .used = d->used,
                           .old_log2 = old ? old->log2_size : 0, .log2_size = log2_size });
    free(old);
}

/* d[key] = value, the hash known. CPython's insertdict(): look the key
   up; if it is there, replace the value; if not, append an entry, first
   resizing the table if no entry is left to append, and put its number
   in the first free slot of the key's probe sequence. */
static int insert(DictObject *d, Object *key, int64_t hash, Object *value)
{
    DictStep st = { .kind = DICT_LOOKUP, .dict = &d->base, .key = key, .hash = hash };
    int64_t ix = lookup(d, key, hash, &st);
    if (ix == DKIX_ERROR)
        return -1;
    st.found = ix;
    dict_step(&st);
    if (ix >= 0) {
        DictEntry *ep = &dict_entries(d->keys)[ix];
        Object *old = ep->value;
        ep->value = incref(value);
        st.kind = DICT_REPLACE;
        dict_step(&st);
        decref(old);            /* last: it may free the old value */
        return 0;
    }
    st.nprobes = 0;
    if (!d->keys)
        resize(d, DICT_LOG_MINSIZE);    /* CPython's insert_to_emptydict() */
    else if (d->keys->usable <= 0)
        resize(d, log2_keysize(d->used * 3));   /* GROWTH_RATE: used * 3 */
    DictKeys *k = d->keys;
    size_t slot = find_empty_slot(k, hash, &st);
    set_index(k, slot, k->nentries);
    dict_entries(k)[k->nentries] = (DictEntry){ hash, incref(key), incref(value) };
    k->usable--;
    k->nentries++;
    d->used++;
    st.kind = DICT_INSERT;
    st.found = k->nentries - 1;
    st.slot = (int64_t)slot;
    dict_step(&st);
    return 0;
}

int dict_setitem(Object *self, Object *key, Object *value)
{
    int64_t hash = key_hash(key);
    if (hash == -1)
        return -1;
    return insert(as_dict(self), key, hash, value);
}

Object *dict_from(Object **kv, int64_t n)
{
    DictObject *d = dict_alloc();
    /* As dict_new_presized(): a display of up to 5 items starts with no
       table, like {}; a longer one gets a table that holds n entries,
       up to 2**17 slots. */
    if (n > USABLE_FRACTION(DICT_MINSIZE))
        d->keys = new_keys(n > USABLE_FRACTION((int64_t)1 << 17) ? 17 : estimate_log2_keysize(n));
    dict_step(&(DictStep){ .kind = DICT_MADE, .dict = &d->base,
                           .log2_size = d->keys ? d->keys->log2_size : 0 });
    int64_t i = 0;
    int r = 0;
    for (; i < n && r == 0; i++)
        r = dict_setitem(&d->base, kv[2 * i], kv[2 * i + 1]);
    for (int64_t j = 0; j < 2 * n; j++)
        decref(kv[j]);
    if (r < 0) {
        decref(&d->base);
        return NULL;
    }
    return &d->base;
}

int dict_getitem_ref(Object *self, Object *key, Object **value)
{
    DictObject *d = as_dict(self);
    int64_t hash = key_hash(key);
    if (hash == -1)
        return -1;
    DictStep st = { .kind = DICT_LOOKUP, .dict = self, .key = key, .hash = hash };
    int64_t ix = lookup(d, key, hash, &st);
    if (ix == DKIX_ERROR)
        return -1;
    st.found = ix;
    dict_step(&st);
    if (ix < 0) {
        *value = NULL;
        return 0;
    }
    *value = incref(dict_entries(d->keys)[ix].value);
    return 1;
}

/* del d[key]: CPython's delitem_common(). The slot that named the entry
   becomes DKIX_DUMMY, so that lookups passing through it keep going; the
   entry's key and value are cleared; usable is not given back. */
static int dict_delitem(DictObject *d, Object *key)
{
    int64_t hash = key_hash(key);
    if (hash == -1)
        return -1;
    DictStep st = { .kind = DICT_LOOKUP, .dict = &d->base, .key = key, .hash = hash };
    int64_t ix = lookup(d, key, hash, &st);
    if (ix == DKIX_ERROR)
        return -1;
    st.found = ix;
    dict_step(&st);
    if (ix == DKIX_EMPTY) {
        key_error(key);
        return -1;
    }
    DictEntry *ep = &dict_entries(d->keys)[ix];
    Object *old_key = ep->key, *old_value = ep->value;
    set_index(d->keys, (size_t)st.slot, DKIX_DUMMY);
    *ep = (DictEntry){ 0, NULL, NULL };
    d->used--;
    st.kind = DICT_DELETE;
    st.found = ix;
    dict_step(&st);
    decref(old_key);
    decref(old_value);
    return 0;
}

bool dict_next(const Object *self, int64_t *pos, Object **key, Object **value)
{
    DictKeys *k = as_dict(self)->keys;
    if (!k)
        return false;
    DictEntry *ep = dict_entries(k);
    while (*pos < k->nentries && !ep[*pos].key)
        (*pos)++;
    if (*pos >= k->nentries)
        return false;
    if (key)
        *key = ep[*pos].key;
    if (value)
        *value = ep[*pos].value;
    (*pos)++;
    return true;
}

/* -------------------------------------------------------------- slots */

/* The entries in order, each key then its value, as CPython's
   dictkeys_decref() gives them back. */
static void drop_keys(DictKeys *k)
{
    if (k) {
        DictEntry *ep = dict_entries(k);
        for (int64_t i = 0; i < k->nentries; i++)
            if (ep[i].key) {
                decref(ep[i].key);
                decref(ep[i].value);
            }
        free(k);
    }
}

static void dict_dealloc(Object *self)
{
    if (object_hook)
        object_hook(self, false);
    gc_untrack(self);
    drop_keys(as_dict(self)->keys);
    object_freed(self);
    gc_free(self);
}

static int dict_traverse(Object *self, VisitFunc visit, void *arg)
{
    DictKeys *k = as_dict(self)->keys;
    if (k) {
        DictEntry *ep = dict_entries(k);
        for (int64_t i = 0; i < k->nentries; i++)
            if (ep[i].key) {
                visit(ep[i].key, arg);
                visit(ep[i].value, arg);
            }
    }
    return 0;
}

/* Empty the dict, as CPython's dict_tp_clear(): the dict is made empty
   first, then the entries' references given back, since giving one back
   may free an object that looks at this dict. */
static int dict_clear(Object *self)
{
    DictKeys *k = as_dict(self)->keys;
    as_dict(self)->keys = NULL;
    as_dict(self)->used = 0;
    drop_keys(k);
    return 0;
}

static int64_t dict_length(Object *self)
{
    return as_dict(self)->used;
}

static Object *dict_subscript(Object *self, Object *key)
{
    Object *v;
    int r = dict_getitem_ref(self, key, &v);
    if (r == 0)
        key_error(key);
    return r > 0 ? v : NULL;
}

static int dict_ass_subscript(Object *self, Object *key, Object *value)
{
    if (!value)
        return dict_delitem(as_dict(self), key);
    return dict_setitem(self, key, value);
}

static int dict_contains(Object *self, Object *key)
{
    int64_t hash = key_hash(key);
    if (hash == -1)
        return -1;
    DictStep st = { .kind = DICT_LOOKUP, .dict = self, .key = key, .hash = hash };
    int64_t ix = lookup(as_dict(self), key, hash, &st);
    if (ix == DKIX_ERROR)
        return -1;
    st.found = ix;
    dict_step(&st);
    return ix >= 0;
}

/* {k: v, ...}, in order, or {...} for a dict already being shown. */
static char *dict_repr(Object *self)
{
    size_t len = 0, room = 64;
    char *out = malloc(room);
    if (!out) {
        perror("minipy");
        exit(2);
    }
    if (!repr_enter(self)) {
        snprintf(out, room, "{...}");
        return out;
    }
    out[len++] = '{';
    int64_t pos = 0;
    Object *key, *value;
    bool first = true;
    while (dict_next(self, &pos, &key, &value)) {
        char *rk = object_repr_alloc(key), *rv = rk ? object_repr_alloc(value) : NULL;
        if (!rv) {
            free(rk);
            free(out);
            repr_leave();
            return NULL;
        }
        size_t need = len + strlen(rk) + strlen(rv) + 8;
        if (need > room) {
            while (room < need)
                room *= 2;
            out = realloc(out, room);
            if (!out) {
                perror("minipy");
                exit(2);
            }
        }
        len += (size_t)snprintf(out + len, room - len, "%s%s: %s", first ? "" : ", ", rk, rv);
        first = false;
        free(rk);
        free(rv);
    }
    snprintf(out + len, room - len, "}");
    repr_leave();
    return out;
}

/* Two dicts are equal if they have the same number of items and every
   key of a is in b with an equal value; the order does not count.
   CPython's dict_equal_lock_held(). */
static int dict_equal(DictObject *a, DictObject *b)
{
    if (a->used != b->used)
        return 0;
    if (!a->keys)
        return 1;
    for (int64_t i = 0; i < a->keys->nentries; i++) {
        DictEntry *ep = &dict_entries(a->keys)[i];
        if (!ep->key)
            continue;
        Object *key = incref(ep->key), *aval = incref(ep->value);
        DictStep st = { 0 };
        int64_t ix = lookup(b, key, ep->hash, &st);
        int cmp = ix == DKIX_ERROR ? -1 : 0;
        if (ix >= 0) {
            Object *bval = incref(dict_entries(b->keys)[ix].value);
            cmp = equal(aval, bval);
            decref(bval);
        }
        decref(key);
        decref(aval);
        if (cmp <= 0)
            return cmp;
    }
    return 1;
}

static Object *dict_richcompare(Object *v, Object *w, CmpOp op)
{
    if (w->type != &Dict_Type || (op != CMP_EQ && op != CMP_NE))
        return incref(NotImplemented);
    int cmp = dict_equal(as_dict(v), as_dict(w));
    if (cmp < 0)
        return NULL;
    return bool_from(cmp == (op == CMP_EQ));
}

/* Only `in`: a dict is not a sequence, but CPython's dict type fills
   sq_contains, which is where `in` looks first. */
static SequenceMethods dict_as_sequence = {
    .sq_contains = dict_contains,
};

TypeObject Dict_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "dict",
    .dealloc = dict_dealloc, .repr_alloc = dict_repr,
    .as_sequence = &dict_as_sequence, .length = dict_length,
    .subscript = dict_subscript, .ass_subscript = dict_ass_subscript,
    .richcompare = dict_richcompare,
    .traverse = dict_traverse, .clear = dict_clear,
};

#define SLOT(f) { (void (*)(void))f, #f }
const SlotName dict_slot_names[] = {
    SLOT(dict_dealloc), SLOT(dict_repr), SLOT(dict_length), SLOT(dict_subscript),
    SLOT(dict_ass_subscript), SLOT(dict_contains), SLOT(dict_richcompare),
    SLOT(dict_traverse), SLOT(dict_clear),
    { NULL, NULL }
};

/* Objects: see object.h. The int and bool types are in intobject.c. */
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "object.h"

int64_t objects_created, objects_freed, frees_deferred;
bool objects_quiet;
#ifdef REF_DEBUG
int64_t ref_total;
#endif
void (*object_hook)(Object *o, bool made);
void (*op_hook)(const OpStep *step);

/* ------------------------------------------------------------- errors */

static char err_buf[400];
static bool err_set;

void err_format(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(err_buf, sizeof err_buf, fmt, ap);
    va_end(ap);
    err_set = true;
}

const char *err_take(void)
{
    if (!err_set)
        return "error with no message";
    err_set = false;
    return err_buf;
}

/* ---------------------------------------------------- the static types */

/* A static object's count should never reach 0: the interpreter holds one
   reference to each of them from start to end. If it does, a decref was
   one too many, and freeing memory the C compiler laid out would be worse
   than stopping. */
void static_dealloc(Object *self)
{
    char buf[64];
    object_repr(self, buf, sizeof buf);
    fprintf(stderr, "minipy: fatal: the reference count of %s reached 0\n", buf);
    abort();
}

static int type_repr(Object *self, char *buf, size_t size)
{
    return snprintf(buf, size, "<class '%s'>", ((TypeObject *)self)->name);
}

static int none_repr(Object *self, char *buf, size_t size)
{
    (void)self;
    return snprintf(buf, size, "None");
}

static int notimplemented_repr(Object *self, char *buf, size_t size)
{
    (void)self;
    return snprintf(buf, size, "NotImplemented");
}

static int none_bool(Object *self)
{
    (void)self;
    return 0;
}

static NumberMethods none_as_number = { .nb_bool = none_bool };

/* None's hash is a constant in CPython since 3.12 (none_hash()). */
static int64_t none_hash(Object *self)
{
    (void)self;
    return 0xFCA86420;
}

/* Types and NotImplemented are hashed by identity, as CPython's default
   tp_hash does: the address, turned so that its low bits, which are 0
   for an aligned object, carry information. */
int64_t hash_pointer(const void *p)
{
    uint64_t y = (uint64_t)(uintptr_t)p;
    int64_t h = (int64_t)(y >> 4 | y << 60);
    return h == -1 ? -2 : h;
}

static int64_t identity_hash(Object *self)
{
    return hash_pointer(self);
}

/* The type of every type, its own included. */
TypeObject Type_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "type",
    .dealloc = static_dealloc, .repr = type_repr, .hash = identity_hash,
};

TypeObject NoneType_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "NoneType",
    .dealloc = static_dealloc, .repr = none_repr, .as_number = &none_as_number,
    .hash = none_hash,
};

TypeObject NotImplementedType_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "NotImplementedType",
    .dealloc = static_dealloc, .repr = notimplemented_repr, .hash = identity_hash,
};

Object None_Object = STATIC_HEADER(&NoneType_Type);
Object NotImplemented_Object = STATIC_HEADER(&NotImplementedType_Type);

/* ------------------------------------------------------- type_ready() */

bool type_is_subtype(const TypeObject *sub, const TypeObject *t)
{
    for (; sub; sub = sub->base_type)
        if (sub == t)
            return true;
    return false;
}

#define COPYSLOT(slot) \
    if (!type->slot) type->slot = base->slot
#define COPYNUM(slot) \
    if (!type->as_number->slot) type->as_number->slot = base->as_number->slot

/* Fill the slots type leaves empty from its base, which is ready first.
   The number slots are copied only into a table the type has: one with
   no table has no number behaviour, inherited or not. */
static void type_ready(TypeObject *type)
{
    TypeObject *base = type->base_type;
    if (type->ready)
        return;
    type->ready = true;
    if (!base)
        return;
    type_ready(base);
    COPYSLOT(dealloc);
    COPYSLOT(repr);
    COPYSLOT(richcompare);
    COPYSLOT(hash);
    COPYSLOT(str);
    COPYSLOT(subscript);
    COPYSLOT(ass_subscript);
    COPYSLOT(repr_alloc);
    COPYSLOT(as_sequence);
    if (type->as_number && base->as_number) {
        COPYNUM(nb_add);
        COPYNUM(nb_subtract);
        COPYNUM(nb_multiply);
        COPYNUM(nb_remainder);
        COPYNUM(nb_power);
        COPYNUM(nb_negative);
        COPYNUM(nb_positive);
        COPYNUM(nb_bool);
        COPYNUM(nb_invert);
        COPYNUM(nb_lshift);
        COPYNUM(nb_rshift);
        COPYNUM(nb_and);
        COPYNUM(nb_xor);
        COPYNUM(nb_or);
        COPYNUM(nb_floor_divide);
        COPYNUM(nb_true_divide);
    }
}

void objects_init(void)
{
    TypeObject *types[] = { &Type_Type, &Int_Type, &Bool_Type, &Float_Type, &Str_Type,
                            &List_Type, &Tuple_Type, &Dict_Type, &NoneType_Type,
                            &NotImplementedType_Type };
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++)
        type_ready(types[i]);
    int_small_init();
}

/* ------------------------------------------------------------ objects */

Object *bool_from(bool b)
{
    return incref(b ? True : False);
}

/* ------------------------------------------------ made and freed */

#ifdef REF_DEBUG
/* The debug build's list of live heap objects, oldest first, linked
   through their headers, as CPython's Py_TRACE_REFS build linked them
   until 3.12 (it keeps a hash table of them since 3.13). The static
   objects are not on it. */
static Object live = { 0, NULL, &live, &live, 0 };
#endif

void object_made(Object *o, TypeObject *type)
{
    o->refcnt = 1;
    o->type = type;
    objects_created++;
#ifdef REF_DEBUG
    ref_total++;                /* the new object's one reference */
    o->serial = objects_quiet ? 0 : objects_created;
    o->live_prev = live.live_prev;
    o->live_next = &live;
    live.live_prev->live_next = o;
    live.live_prev = o;
#endif
}

void object_freed(Object *o)
{
    objects_freed++;
#ifdef REF_DEBUG
    o->live_prev->live_next = o->live_next;
    o->live_next->live_prev = o->live_prev;
#else
    (void)o;
#endif
}

void refs_report(FILE *out)
{
#ifdef REF_DEBUG
    fprintf(out, "[refs] total references: %" PRId64 "\n", ref_total);
    for (Object *o = live.live_next; o != &live; o = o->live_next) {
        char buf[60];
        object_repr(o, buf, sizeof buf);
        if (o->serial)
            fprintf(out, "[refs] alive: %s #%" PRId64 ", refcnt %" PRId64 ": %s\n", o->type->name,
                    o->serial, o->refcnt, buf);
        else
            fprintf(out, "[refs] alive: %s of the interpreter's own, refcnt %" PRId64 ": %s\n",
                    o->type->name, o->refcnt, buf);
    }
#endif
    char changed[200];
    int n = static_objects_changed(changed, sizeof changed);
    fprintf(out, "[refs] %" PRId64 " objects alive: %" PRId64 " made, %" PRId64 " freed; ",
            objects_created - objects_freed, objects_created, objects_freed);
    if (frees_deferred)
        fprintf(out, "%" PRId64 " free%s put off; ", frees_deferred,
                frees_deferred == 1 ? "" : "s");
    if (n)
        fprintf(out, "static objects changed: %s\n", changed);
    else
        fprintf(out, "static objects back to their starting counts\n");
}

/* The count reached 0: the type knows how to free its objects. Freeing a
   list, tuple or dict gives back its references to its items, which can
   free them in turn, each one a C call deeper: a list nested a million
   deep would need a million nested calls and overflow the C stack. So,
   as CPython's _Py_Dealloc() does, an object whose count reaches 0 that
   deep is put on a list instead, and freed when the outermost free
   returns, from the top of the stack again. */
#define MAX_FREE_DEPTH 1000

static int free_depth;          /* frees running, one inside the other */
static Object **later;          /* objects waiting to be freed, a stack */
static int64_t nlater, later_room;

void object_dealloc(Object *o)
{
    if (free_depth >= MAX_FREE_DEPTH) {
        if (nlater == later_room) {
            later_room = later_room ? 2 * later_room : 256;
            later = realloc(later, sizeof *later * (size_t)later_room);
            if (!later) {
                perror("minipy");
                exit(2);
            }
        }
        later[nlater++] = o;
        frees_deferred++;
        return;
    }
    free_depth++;
    o->type->dealloc(o);
    if (free_depth == 1) {
        /* The outermost free: what was put off is freed here, the last
           put off first, and may put off more. */
        while (nlater > 0) {
            Object *p = later[--nlater];
            p->type->dealloc(p);
        }
        free(later);
        later = NULL;
        later_room = 0;
    }
    free_depth--;
}

/* When a repr is cut short to fit, the cut can fall inside a character's
   UTF-8 bytes: drop that character's leading bytes, so that what is left
   is valid UTF-8 (the tracers write it into JSON). */
static void trim_partial_utf8(char *buf, size_t size, int n)
{
    if (n < 0 || size == 0 || (size_t)n < size)
        return;                 /* nothing was cut */
    size_t len = strlen(buf), start = len;
    while (start > 0 && ((unsigned char)buf[start - 1] & 0xC0) == 0x80)
        start--;                /* back over continuation bytes */
    if (start == 0)
        return;
    unsigned char lead = (unsigned char)buf[start - 1];
    size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if (len - (start - 1) < need)
        buf[start - 1] = '\0';
}

int object_repr(Object *o, char *buf, size_t size)
{
    int n;
    if (o->type->repr_alloc) {
        char *text = o->type->repr_alloc(o);
        if (!text) {
            if (size)
                buf[0] = '\0';
            return -1;
        }
        n = snprintf(buf, size, "%s", text);
        free(text);
    } else {
        n = o->type->repr(o, buf, size);
    }
    trim_partial_utf8(buf, size, n);
    return n;
}

/* The repr slot is like snprintf(): ask for the length, then write. A
   type with repr_alloc makes the text once, which matters for a list of
   lists: asking each level twice would double the work at each level. */
char *object_repr_alloc(Object *o)
{
    if (o->type->repr_alloc)
        return o->type->repr_alloc(o);
    char small[64];
    int n = object_repr(o, small, sizeof small);
    if (n < 0)
        return NULL;
    char *buf = malloc((size_t)n + 1);
    if (!buf) {
        perror("minipy");
        exit(2);
    }
    if ((size_t)n < sizeof small)
        memcpy(buf, small, (size_t)n + 1);
    else
        object_repr(o, buf, (size_t)n + 1);
    return buf;
}

/* ---------------------------------------------------------- operators */

static void op_step(OpStep s)
{
    if (op_hook)
        op_hook(&s);
}

/* The function in slot of t's number table, or NULL. slot is an offset
   into NumberMethods, so one function serves every operator. */
static BinaryFunc number_slot(const TypeObject *t, size_t slot)
{
    if (!t->as_number)
        return NULL;
    return *(const BinaryFunc *)((const char *)t->as_number + slot);
}

/* v's type's slot first, then w's, unless w has the same type or the same
   function there. A slot that returns NotImplemented passes the turn on.
   CPython's binary_op1() also tries w first when w's type is a subclass of
   v's; minipy has no subclass that needs it yet (see the lesson). */
static Object *binary_op1(Object *v, Object *w, size_t slot)
{
    BinaryFunc slotv = number_slot(v->type, slot);
    op_step((OpStep){ .kind = OP_SLOT_V, .v = v, .w = w, .slot = slot, .fn = slotv,
                      .type = v->type });
    BinaryFunc slotw = NULL;
    if (w->type != v->type) {
        slotw = number_slot(w->type, slot);
        if (slotw == slotv)
            slotw = NULL;
    }
    op_step((OpStep){ .kind = OP_SLOT_W, .v = v, .w = w, .slot = slot, .fn = slotw,
                      .type = w->type });
    if (slotv) {
        Object *x = slotv(v, w);
        op_step((OpStep){ .kind = OP_CALLED, .v = v, .w = w, .slot = slot, .fn = slotv,
                          .type = v->type, .result = x });
        if (x != NotImplemented)
            return x;
        decref(x);
    }
    if (slotw) {
        Object *x = slotw(v, w);
        op_step((OpStep){ .kind = OP_CALLED, .v = v, .w = w, .slot = slot, .fn = slotw,
                          .type = w->type, .result = x });
        if (x != NotImplemented)
            return x;
        decref(x);
    }
    return incref(NotImplemented);
}

/* n * seq or seq * n, once the number slots have declined: n must be an
   int, as in CPython's sequence_repeat(). f is seq's sq_repeat, or its
   sq_inplace_repeat for *=. */
static Object *sequence_repeat(SizeArgFunc f, Object *seq, Object *n)
{
    int64_t count;
    if (!is_int(n)) {
        err_format("TypeError: can't multiply sequence by non-int of type '%s'", n->type->name);
        return NULL;
    }
    if (!index_value(n, &count, "OverflowError"))
        return NULL;
    return f(seq, count);
}

static void seq_step(Object *v, Object *w, const TypeObject *type, const char *seq_slot,
                     void (*fn)(void))
{
    op_step((OpStep){ .kind = OP_SEQUENCE, .v = v, .w = w, .type = type,
                      .seq_slot = seq_slot, .seq_fn = fn });
}

static bool has_seq(const Object *o, size_t which)
{
    const SequenceMethods *m = o->type->as_sequence;
    return m && (which == 0 ? m->sq_concat != NULL : m->sq_repeat != NULL);
}

Object *binary_op(Object *v, Object *w, size_t slot, const char *op_name)
{
    op_step((OpStep){ .kind = OP_START, .v = v, .w = w, .slot = slot, .op_name = op_name });
    Object *r = binary_op1(v, w, slot);
    /* No number slot took + or *: a sequence can, as in CPython's
       PyNumber_Add() and PyNumber_Multiply(). */
    if (r == NotImplemented && slot == NB_SLOT(nb_add) && has_seq(v, 0)) {
        decref(r);
        seq_step(v, w, v->type, "sq_concat", (void (*)(void))v->type->as_sequence->sq_concat);
        return v->type->as_sequence->sq_concat(v, w);
    }
    if (r == NotImplemented && slot == NB_SLOT(nb_multiply) &&
        (has_seq(v, 1) || has_seq(w, 1))) {
        decref(r);
        Object *seq = has_seq(v, 1) ? v : w, *n = seq == v ? w : v;
        SizeArgFunc f = seq->type->as_sequence->sq_repeat;
        seq_step(v, w, seq->type, "sq_repeat", (void (*)(void))f);
        return sequence_repeat(f, seq, n);
    }
    if (r == NotImplemented) {
        decref(r);
        op_step((OpStep){ .kind = OP_TYPE_ERROR, .v = v, .w = w, .slot = slot,
                          .op_name = op_name });
        err_format("TypeError: unsupported operand type(s) for %s: '%s' and '%s'", op_name,
                   v->type->name, w->type->name);
        return NULL;
    }
    return r;
}

/* minipy has no in-place number slots, so the number part is binary_op1()
   with the plain slot, which is what CPython falls back on when a type
   has no nb_inplace_add. A list's sq_inplace_concat changes the list
   itself, so after xs += ys every name for xs sees the new items. */
Object *inplace_op(Object *v, Object *w, size_t slot, const char *op_name)
{
    if (slot != NB_SLOT(nb_add) && slot != NB_SLOT(nb_multiply))
        return binary_op(v, w, slot, op_name);
    op_step((OpStep){ .kind = OP_START, .v = v, .w = w, .slot = slot, .op_name = op_name,
                      .inplace = true });
    Object *r = binary_op1(v, w, slot);
    if (r != NotImplemented)
        return r;
    decref(r);
    const SequenceMethods *mv = v->type->as_sequence, *mw = w->type->as_sequence;
    if (slot == NB_SLOT(nb_add) && mv) {
        BinaryFunc f = mv->sq_inplace_concat ? mv->sq_inplace_concat : mv->sq_concat;
        if (f) {
            seq_step(v, w, v->type, mv->sq_inplace_concat ? "sq_inplace_concat" : "sq_concat",
                     (void (*)(void))f);
            return f(v, w);
        }
    }
    if (slot == NB_SLOT(nb_multiply)) {
        if (mv) {
            SizeArgFunc f = mv->sq_inplace_repeat ? mv->sq_inplace_repeat : mv->sq_repeat;
            if (f) {
                seq_step(v, w, v->type, mv->sq_inplace_repeat ? "sq_inplace_repeat"
                                                              : "sq_repeat", (void (*)(void))f);
                return sequence_repeat(f, v, w);
            }
        } else if (mw && mw->sq_repeat) {      /* w is not changed: no in-place */
            seq_step(v, w, w->type, "sq_repeat", (void (*)(void))mw->sq_repeat);
            return sequence_repeat(mw->sq_repeat, w, v);
        }
    }
    op_step((OpStep){ .kind = OP_TYPE_ERROR, .v = v, .w = w, .slot = slot, .op_name = op_name });
    err_format("TypeError: unsupported operand type(s) for %s: '%s' and '%s'", op_name,
               v->type->name, w->type->name);
    return NULL;
}

Object *unary_op(Object *v, size_t slot, const char *op_name)
{
    UnaryFunc f = NULL;
    if (v->type->as_number)
        f = *(const UnaryFunc *)((const char *)v->type->as_number + slot);
    if (!f) {
        err_format("TypeError: bad operand type for unary %s: '%s'", op_name, v->type->name);
        return NULL;
    }
    return f(v);
}

/* a < b is also b > a: the operation to ask of the other operand. */
static const CmpOp swapped[] = { CMP_GT, CMP_GE, CMP_EQ, CMP_NE, CMP_LT, CMP_LE };
static const char *const cmp_symbols[] = { "<", "<=", "==", "!=", ">", ">=" };

/* v's type's richcompare first, then w's with the operands swapped. If
   both decline, == and != compare identity, and the orderings fail. */
Object *rich_compare(Object *v, Object *w, CmpOp op)
{
    RichCmpFunc f;
    Object *r;
    if ((f = v->type->richcompare) != NULL) {
        r = f(v, w, op);
        if (r != NotImplemented)
            return r;
        decref(r);
    }
    if ((f = w->type->richcompare) != NULL) {
        r = f(w, v, swapped[op]);
        if (r != NotImplemented)
            return r;
        decref(r);
    }
    switch (op) {
    case CMP_EQ:
        return bool_from(v == w);
    case CMP_NE:
        return bool_from(v != w);
    default:
        err_format("TypeError: '%s' not supported between instances of '%s' and '%s'",
                   cmp_symbols[op], v->type->name, w->type->name);
        return NULL;
    }
}

/* Python's truth: the type's nb_bool if it has one, else whether its
   length is not 0, as in CPython's PyObject_IsTrue(); true otherwise. */
int is_true(Object *v)
{
    if (v == True)
        return 1;
    if (v == False || v == None)
        return 0;
    if (v->type->as_number && v->type->as_number->nb_bool)
        return v->type->as_number->nb_bool(v);
    if ((v->type->as_sequence && v->type->as_sequence->sq_length) || v->type->length) {
        int64_t n = object_length(v);
        return n < 0 ? -1 : n != 0;
    }
    return 1;
}

/* ------------------------------------------- str(), len(), hash(), [] */

Object *object_str(Object *o)
{
    if (o->type->str)
        return o->type->str(o);
    char *text = object_repr_alloc(o);
    if (!text)
        return NULL;
    Object *s = str_from_utf8(text, (int64_t)strlen(text));
    free(text);
    return s;
}

int64_t object_length(Object *o)
{
    if (o->type->as_sequence && o->type->as_sequence->sq_length)
        return o->type->as_sequence->sq_length(o);
    if (o->type->length)
        return o->type->length(o);
    err_format("TypeError: object of type '%s' has no len()", o->type->name);
    return -1;
}

int64_t object_hash(Object *o)
{
    if (o->type->hash)
        return o->type->hash(o);
    err_format("TypeError: unhashable type: '%s'", o->type->name);
    return -1;
}

Object *object_getitem(Object *o, Object *key)
{
    if (o->type->subscript)
        return o->type->subscript(o, key);
    err_format("TypeError: '%s' object is not subscriptable", o->type->name);
    return NULL;
}

/* PySequence_Contains(): the container's sq_contains. CPython would then
   iterate over the container; minipy has no iteration yet, and every
   container it has fills sq_contains. */
int object_contains(Object *container, Object *item)
{
    SequenceMethods *sq = container->type->as_sequence;
    if (sq && sq->sq_contains)
        return sq->sq_contains(container, item);
    err_format("TypeError: argument of type '%s' is not a container or iterable",
               container->type->name);
    return -1;
}

/* PyObject_DelItem(): the mapping's ass_subscript with no value. */
int object_delitem(Object *o, Object *key)
{
    if (o->type->ass_subscript)
        return o->type->ass_subscript(o, key, NULL);
    err_format("TypeError: '%s' object doesn't support item deletion", o->type->name);
    return -1;
}

int object_setitem(Object *o, Object *key, Object *value)
{
    if (o->type->ass_subscript)
        return o->type->ass_subscript(o, key, value);
    err_format("TypeError: '%s' object does not support item assignment", o->type->name);
    return -1;
}

bool index_value(Object *key, int64_t *out, const char *error)
{
    if (int_as_int64(key, out))
        return true;
    err_format("%s: cannot fit 'int' into an index-sized integer", error);
    return false;
}

/* -------------------------------------------------------------- --refs */

int static_objects_changed(char *buf, size_t size)
{
    Object *statics[] = { &Type_Type.base, &Int_Type.base, &Bool_Type.base,
                          &Float_Type.base, &Str_Type.base, &List_Type.base,
                          &Tuple_Type.base, &Dict_Type.base, &NoneType_Type.base,
                          &NotImplementedType_Type.base, None, True, False, NotImplemented };
    const char *names[] = { "type", "int", "bool", "float", "str", "list", "tuple", "dict",
                            "NoneType", "NotImplementedType",
                            "None", "True", "False", "NotImplemented" };
    int n = 0;
    size_t used = 0;
    buf[0] = '\0';
    for (size_t i = 0; i < sizeof statics / sizeof statics[0]; i++) {
        if (statics[i]->refcnt == IMMORTAL_REFCNT)
            continue;
        if (used < size)
            used += (size_t)snprintf(buf + used, size - used, "%s%s %" PRId64, n ? ", " : "",
                                     names[i], statics[i]->refcnt);
        n++;
    }
    return n;
}

/* ------------------------------------------------------ slot names */

#define SLOT(f) { (void (*)(void))f, #f }
static const SlotName object_slot_names[] = {
    SLOT(static_dealloc), SLOT(type_repr), SLOT(none_repr), SLOT(notimplemented_repr),
    SLOT(none_bool), SLOT(none_hash), SLOT(identity_hash), { NULL, NULL }
};

const char *slot_function_name(void (*fn)(void))
{
    const SlotName *tables[] = { object_slot_names, int_slot_names, float_slot_names,
                                 str_slot_names, list_slot_names, tuple_slot_names,
                                 dict_slot_names };
    for (size_t t = 0; t < sizeof tables / sizeof tables[0]; t++)
        for (const SlotName *s = tables[t]; s->name; s++)
            if (s->fn == fn)
                return s->name;
    return NULL;
}

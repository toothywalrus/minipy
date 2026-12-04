/* Objects: see object.h. The int and bool types are in intobject.c. */
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "object.h"

int64_t objects_created, objects_freed;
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

/* The type of every type, its own included. */
TypeObject Type_Type = {
    .base = { 1, &Type_Type }, .name = "type",
    .dealloc = static_dealloc, .repr = type_repr,
};

TypeObject NoneType_Type = {
    .base = { 1, &Type_Type }, .name = "NoneType",
    .dealloc = static_dealloc, .repr = none_repr, .as_number = &none_as_number,
};

TypeObject NotImplementedType_Type = {
    .base = { 1, &Type_Type }, .name = "NotImplementedType",
    .dealloc = static_dealloc, .repr = notimplemented_repr,
};

Object None_Object = { 1, &NoneType_Type };
Object NotImplemented_Object = { 1, &NotImplementedType_Type };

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
    TypeObject *types[] = { &Type_Type, &Int_Type, &Bool_Type, &Float_Type, &NoneType_Type,
                            &NotImplementedType_Type };
    for (size_t i = 0; i < sizeof types / sizeof types[0]; i++)
        type_ready(types[i]);
}

/* ------------------------------------------------------------ objects */

Object *bool_from(bool b)
{
    return incref(b ? True : False);
}

/* The count reached 0: the type knows how to free its objects. */
void object_dealloc(Object *o)
{
    o->type->dealloc(o);
}

int object_repr(Object *o, char *buf, size_t size)
{
    return o->type->repr(o, buf, size);
}

/* The repr slot is like snprintf(): ask for the length, then write. */
char *object_repr_alloc(Object *o)
{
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

Object *binary_op(Object *v, Object *w, size_t slot, const char *op_name)
{
    op_step((OpStep){ .kind = OP_START, .v = v, .w = w, .slot = slot, .op_name = op_name });
    Object *r = binary_op1(v, w, slot);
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

/* Python's truth: the type's nb_bool if it has one; true otherwise. */
int is_true(Object *v)
{
    if (v == True)
        return 1;
    if (v == False || v == None)
        return 0;
    if (v->type->as_number && v->type->as_number->nb_bool)
        return v->type->as_number->nb_bool(v);
    return 1;
}

/* -------------------------------------------------------------- --refs */

int static_objects_changed(char *buf, size_t size)
{
    Object *statics[] = { &Type_Type.base, &Int_Type.base, &Bool_Type.base,
                          &Float_Type.base, &NoneType_Type.base,
                          &NotImplementedType_Type.base, None, True, False, NotImplemented };
    const char *names[] = { "type", "int", "bool", "float", "NoneType", "NotImplementedType",
                            "None", "True", "False", "NotImplemented" };
    int n = 0;
    size_t used = 0;
    buf[0] = '\0';
    for (size_t i = 0; i < sizeof statics / sizeof statics[0]; i++) {
        if (statics[i]->refcnt == 1)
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
    SLOT(none_bool), { NULL, NULL }
};

const char *slot_function_name(void (*fn)(void))
{
    const SlotName *tables[] = { object_slot_names, int_slot_names, float_slot_names };
    for (size_t t = 0; t < sizeof tables / sizeof tables[0]; t++)
        for (const SlotName *s = tables[t]; s->name; s++)
            if (s->fn == fn)
                return s->name;
    return NULL;
}

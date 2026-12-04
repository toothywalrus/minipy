/* The int and bool types, and their slots.
 *
 * Each slot is a function of objects. A binary one first checks that both
 * operands are ints (bools are ints too) and returns NotImplemented if
 * not, so that binary_op() can try the other operand's type or report a
 * TypeError: CPython's long methods do the same with CHECK_BINOP.
 *
 * bool fills in only &, | and ^, which give a bool when both operands are
 * bools. Every other number slot, and richcompare, it gets from int in
 * type_ready(): True + True is int_add(True, True), which makes the int 2.
 */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

#include "object.h"

/* ------------------------------------------------------------ objects */

static void int_dealloc(Object *self)
{
    if (object_hook)
        object_hook(self, false);
    objects_freed++;
    free(self);
}

Object *int_new(int64_t value)
{
    IntObject *o = malloc(sizeof *o);
    if (!o) {
        perror("minipy");
        exit(2);
    }
    o->base.refcnt = 1;
    o->base.type = &Int_Type;
    o->value = value;
    objects_created++;
    if (object_hook)
        object_hook(&o->base, true);
    return &o->base;
}

static int int_repr(Object *self, char *buf, size_t size)
{
    return snprintf(buf, size, "%" PRId64, int_value(self));
}

static int bool_repr(Object *self, char *buf, size_t size)
{
    return snprintf(buf, size, "%s", self == True ? "True" : "False");
}

/* --------------------------------------------------------- arithmetic */

/* Each operator on two int64_t values, as Python defines it, or an error.
   Signed overflow is undefined behaviour in C, so every check happens
   before the operation that could overflow. */

#define CHECK_BINOP(a, b) \
    if (!is_int(a) || !is_int(b)) return incref(NotImplemented)

static Object *overflow(void)
{
    err_format("OverflowError: result does not fit in 64 bits");
    return NULL;
}

static bool mul_overflows(int64_t a, int64_t b)
{
    if (a > 0)
        return b > 0 ? a > INT64_MAX / b : b < INT64_MIN / a;
    if (b > 0)
        return a < INT64_MIN / b;
    return a != 0 && b < INT64_MAX / a;
}

static Object *int_add(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    int64_t a = int_value(v), b = int_value(w);
    if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))
        return overflow();
    return int_new(a + b);
}

static Object *int_sub(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    int64_t a = int_value(v), b = int_value(w);
    if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b))
        return overflow();
    return int_new(a - b);
}

static Object *int_mul(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    int64_t a = int_value(v), b = int_value(w);
    if (mul_overflows(a, b))
        return overflow();
    return int_new(a * b);
}

/* // and %: C rounds the quotient toward zero; Python rounds it down, and
   gives the remainder the sign of the divisor. */
static Object *int_divmod(Object *v, Object *w, bool mod)
{
    CHECK_BINOP(v, w);
    int64_t a = int_value(v), b = int_value(w);
    if (b == 0) {
        err_format("ZeroDivisionError: division by zero");
        return NULL;
    }
    if (b == -1) {              /* INT64_MIN / -1 overflows in C */
        if (mod)
            return int_new(0);
        if (a == INT64_MIN)
            return overflow();
        return int_new(-a);
    }
    int64_t r = a % b;
    if (mod)
        return int_new(r != 0 && (r < 0) != (b < 0) ? r + b : r);
    return int_new(a / b - (r != 0 && (r < 0) != (b < 0)));
}

static Object *int_floor_divide(Object *v, Object *w) { return int_divmod(v, w, false); }
static Object *int_remainder(Object *v, Object *w) { return int_divmod(v, w, true); }

static Object *int_power(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    int64_t a = int_value(v), b = int_value(w), r = 1;
    if (b < 0) {
        if (a == 0)
            err_format("ZeroDivisionError: zero to a negative power");
        else
            err_format("a negative power is not supported yet: it makes a float");
        return NULL;
    }
    while (b > 0) {             /* square and multiply */
        if (b & 1) {
            if (mul_overflows(r, a))
                return overflow();
            r *= a;
        }
        b >>= 1;
        if (b > 0) {
            if (mul_overflows(a, a))
                return overflow();
            a *= a;
        }
    }
    return int_new(r);
}

static Object *int_lshift(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    int64_t a = int_value(v), b = int_value(w);
    if (b < 0) {
        err_format("ValueError: negative shift count");
        return NULL;
    }
    if (a == 0)
        return int_new(0);
    if (b == 63 && a == -1)
        return int_new(INT64_MIN);
    /* Shifting a negative number left is undefined in C: multiply. */
    if (b >= 63 || mul_overflows(a, (int64_t)1 << b))
        return overflow();
    return int_new(a * ((int64_t)1 << b));
}

static Object *int_rshift(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    int64_t a = int_value(v), b = int_value(w);
    if (b < 0) {
        err_format("ValueError: negative shift count");
        return NULL;
    }
    if (b > 63)
        b = 63;
    /* Python rounds down. C leaves >> of a negative number to the
       compiler, so shift the non-negative -1 - a instead. */
    return int_new(a >= 0 ? a >> b : -1 - ((-1 - a) >> b));
}

static Object *int_and(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    return int_new(int_value(v) & int_value(w));
}

static Object *int_or(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    return int_new(int_value(v) | int_value(w));
}

static Object *int_xor(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    return int_new(int_value(v) ^ int_value(w));
}

static Object *int_negative(Object *v)
{
    if (int_value(v) == INT64_MIN)
        return overflow();
    return int_new(-int_value(v));
}

/* +x is x, but +True is the int 1. */
static Object *int_positive(Object *v)
{
    return v->type == &Int_Type ? incref(v) : int_new(int_value(v));
}

static Object *int_invert(Object *v)
{
    return int_new(~int_value(v));
}

static int int_bool(Object *v)
{
    return int_value(v) != 0;
}

static Object *int_richcompare(Object *v, Object *w, CmpOp op)
{
    CHECK_BINOP(v, w);
    int64_t a = int_value(v), b = int_value(w);
    switch (op) {
    case CMP_LT: return bool_from(a < b);
    case CMP_LE: return bool_from(a <= b);
    case CMP_EQ: return bool_from(a == b);
    case CMP_NE: return bool_from(a != b);
    case CMP_GT: return bool_from(a > b);
    case CMP_GE: return bool_from(a >= b);
    }
    return incref(NotImplemented);
}

/* --------------------------------------------------------------- bool */

/* &, | and ^ of two bools is a bool; with an int, it is int's. */
static Object *bool_and(Object *a, Object *b)
{
    if (a->type != &Bool_Type || b->type != &Bool_Type)
        return Int_Type.as_number->nb_and(a, b);
    return bool_from(a == True && b == True);
}

static Object *bool_or(Object *a, Object *b)
{
    if (a->type != &Bool_Type || b->type != &Bool_Type)
        return Int_Type.as_number->nb_or(a, b);
    return bool_from(a == True || b == True);
}

static Object *bool_xor(Object *a, Object *b)
{
    if (a->type != &Bool_Type || b->type != &Bool_Type)
        return Int_Type.as_number->nb_xor(a, b);
    return bool_from((a == True) != (b == True));
}

/* -------------------------------------------------------------- types */

static NumberMethods int_as_number = {
    .nb_add = int_add,
    .nb_subtract = int_sub,
    .nb_multiply = int_mul,
    .nb_remainder = int_remainder,
    .nb_power = int_power,
    .nb_negative = int_negative,
    .nb_positive = int_positive,
    .nb_bool = int_bool,
    .nb_invert = int_invert,
    .nb_lshift = int_lshift,
    .nb_rshift = int_rshift,
    .nb_and = int_and,
    .nb_xor = int_xor,
    .nb_or = int_or,
    .nb_floor_divide = int_floor_divide,
};

/* Only &, | and ^: the rest are int's, copied in by type_ready(). */
static NumberMethods bool_as_number = {
    .nb_and = bool_and,
    .nb_xor = bool_xor,
    .nb_or = bool_or,
};

TypeObject Int_Type = {
    .base = { 1, &Type_Type }, .name = "int",
    .dealloc = int_dealloc, .repr = int_repr,
    .as_number = &int_as_number, .richcompare = int_richcompare,
};

/* bool's objects are static: its dealloc is static_dealloc(), not the
   int_dealloc() it would get from int, which would free() True. */
TypeObject Bool_Type = {
    .base = { 1, &Type_Type }, .name = "bool", .base_type = &Int_Type,
    .dealloc = static_dealloc, .repr = bool_repr, .as_number = &bool_as_number,
};

IntObject True_Object = { { 1, &Bool_Type }, 1 };
IntObject False_Object = { { 1, &Bool_Type }, 0 };

#define SLOT(f) { (void (*)(void))f, #f }
const SlotName int_slot_names[] = {
    SLOT(int_dealloc), SLOT(int_repr), SLOT(bool_repr),
    SLOT(int_add), SLOT(int_sub), SLOT(int_mul), SLOT(int_remainder), SLOT(int_power),
    SLOT(int_negative), SLOT(int_positive), SLOT(int_bool), SLOT(int_invert),
    SLOT(int_lshift), SLOT(int_rshift), SLOT(int_and), SLOT(int_xor), SLOT(int_or),
    SLOT(int_floor_divide), SLOT(int_richcompare),
    SLOT(bool_and), SLOT(bool_xor), SLOT(bool_or),
    { NULL, NULL }
};

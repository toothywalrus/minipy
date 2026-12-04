/* The float type: a C double behind the header, as CPython's PyFloatObject.
 *
 * The slots take an int on either side: to_double() converts it, so
 * 1 + 2.5 is int_add(), which declines, then float_add(1, 2.5). Every
 * operation is the C one on doubles; // and % and ** add Python's rules
 * on top, ported from CPython's Objects/floatobject.c.
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "literal.h"
#include "object.h"

static void float_dealloc(Object *self)
{
    if (object_hook)
        object_hook(self, false);
    objects_freed++;
    free(self);
}

Object *float_new(double value)
{
    FloatObject *o = malloc(sizeof *o);
    if (!o) {
        perror("minipy");
        exit(2);
    }
    o->base.refcnt = 1;
    o->base.type = &Float_Type;
    o->value = value;
    objects_created++;
    if (object_hook)
        object_hook(&o->base, true);
    return &o->base;
}

static int float_repr_slot(Object *self, char *buf, size_t size)
{
    char tmp[40];
    float_repr(tmp, sizeof tmp, float_value(self));
    return snprintf(buf, size, "%s", tmp);
}

/* A float operand, or an int converted to the nearest double: 1, or 0 for
   NotImplemented (neither), or -1 with an error set (an int too large).
   CPython's CONVERT_TO_DOUBLE macro. */
static int to_double(const Object *o, double *d)
{
    if (is_float(o)) {
        *d = float_value(o);
        return 1;
    }
    if (is_int(o))
        return int_as_double(o, d) ? 1 : -1;
    return 0;
}

#define CONVERT(o, d)                                       \
    do {                                                    \
        int ok_ = to_double(o, &(d));                       \
        if (ok_ <= 0)                                       \
            return ok_ < 0 ? NULL : incref(NotImplemented); \
    } while (0)

static Object *zero_division(void)
{
    err_format("ZeroDivisionError: division by zero");
    return NULL;
}

static Object *float_add(Object *v, Object *w)
{
    double a, b;
    CONVERT(v, a);
    CONVERT(w, b);
    return float_new(a + b);
}

static Object *float_sub(Object *v, Object *w)
{
    double a, b;
    CONVERT(v, a);
    CONVERT(w, b);
    return float_new(a - b);
}

static Object *float_mul(Object *v, Object *w)
{
    double a, b;
    CONVERT(v, a);
    CONVERT(w, b);
    return float_new(a * b);
}

static Object *float_div(Object *v, Object *w)
{
    double a, b;
    CONVERT(v, a);
    CONVERT(w, b);
    if (b == 0.0)
        return zero_division();
    return float_new(a / b);
}

/* Python's divmod for floats, as CPython's _float_div_mod(): C's fmod()
   gives a remainder with the sign of vx, which moves over by wx where the
   signs differ, and the quotient is snapped to the nearest integer. */
static void div_mod(double vx, double wx, double *floordiv, double *mod)
{
    double div;
    *mod = fmod(vx, wx);
    div = (vx - *mod) / wx;
    if (*mod) {
        if ((wx < 0) != (*mod < 0)) {
            *mod += wx;
            div -= 1.0;
        }
    } else {
        *mod = copysign(0.0, wx);
    }
    if (div) {
        *floordiv = floor(div);
        if (div - *floordiv > 0.5)
            *floordiv += 1.0;
    } else {
        *floordiv = copysign(0.0, vx / wx);
    }
}

static Object *float_floor_div(Object *v, Object *w)
{
    double a, b, q, r;
    CONVERT(v, a);
    CONVERT(w, b);
    if (b == 0.0)
        return zero_division();
    div_mod(a, b, &q, &r);
    return float_new(q);
}

static Object *float_rem(Object *v, Object *w)
{
    double a, b, q, r;
    CONVERT(v, a);
    CONVERT(w, b);
    if (b == 0.0)
        return zero_division();
    div_mod(a, b, &q, &r);
    return float_new(r);
}

#define IS_ODD_INTEGER(x) (fmod(fabs(x), 2.0) == 1.0)

/* CPython's float_pow(): the special cases C's pow() is not trusted with,
   then pow(). A negative number to a fractional power is a complex number
   in Python; minipy has none and stops. */
Object *float_power(Object *v, Object *w)
{
    double iv, iw, ix;
    bool negate = false;
    CONVERT(v, iv);
    CONVERT(w, iw);
    if (iw == 0)
        return float_new(1.0);
    if (isnan(iv))
        return float_new(iv);
    if (isnan(iw))
        return float_new(iv == 1.0 ? 1.0 : iw);
    if (isinf(iw)) {
        iv = fabs(iv);
        if (iv == 1.0)
            return float_new(1.0);
        return float_new((iw > 0.0) == (iv > 1.0) ? fabs(iw) : 0.0);
    }
    if (isinf(iv)) {
        bool odd = IS_ODD_INTEGER(iw);
        if (iw > 0.0)
            return float_new(odd ? iv : fabs(iv));
        return float_new(odd ? copysign(0.0, iv) : 0.0);
    }
    if (iv == 0.0) {
        if (iw < 0.0) {
            err_format("ZeroDivisionError: zero to a negative power");
            return NULL;
        }
        return float_new(IS_ODD_INTEGER(iw) ? iv : 0.0);
    }
    if (iv < 0.0) {
        if (iw != floor(iw)) {
            err_format("complex numbers are not supported: a negative number "
                       "to a fractional power");
            return NULL;
        }
        iv = -iv;
        negate = IS_ODD_INTEGER(iw);
    }
    if (iv == 1.0)
        return float_new(negate ? -1.0 : 1.0);
    errno = 0;
    ix = pow(iv, iw);
    if (isinf(ix)) {
        /* CPython raises OverflowError from errno: its number and the C
           library's text for it, "Result too large" on macOS. */
        err_format("OverflowError: (%d, '%s')", ERANGE, strerror(ERANGE));
        return NULL;
    }
    return float_new(negate ? -ix : ix);
}

static Object *float_neg(Object *v)
{
    return float_new(-float_value(v));
}

static Object *float_pos(Object *v)
{
    return incref(v);
}

static int float_bool(Object *v)
{
    return float_value(v) != 0.0;
}

/* v is the float: rich_compare() calls this slot with its own type's
   operand first. Two floats compare as doubles. An int is compared with
   the float exactly, not converted: 2**53 + 1 is not 2.0**53, though it
   converts to it, and 10**400 is more than any float but inf. nan is
   unordered: only != is true. */
static Object *float_richcompare(Object *v, Object *w, CmpOp op)
{
    double a = float_value(v), b;
    if (is_int(w)) {
        if (isnan(a))
            return bool_from(op == CMP_NE);
        /* compare a with w as 0 with b */
        int c = isinf(a) ? (a > 0 ? 1 : -1) : -int_compare_double(w, a);
        a = c;
        b = 0;
    } else if (is_float(w)) {
        b = float_value(w);
    } else {
        return incref(NotImplemented);
    }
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

/* The value modulo 2**61 - 1, as for ints, so that hash(2.0) == hash(2):
   CPython's _Py_HashDouble(). The double is m * 2**e with 0.5 <= m < 1;
   m is taken 28 bits at a time, then the result is multiplied by 2**e,
   which modulo 2**61 - 1 is a rotation. inf hashes to 314159 and -inf to
   its negative; nan, which equals nothing, is hashed by identity. */
#define HASH_BITS 61
#define HASH_MODULUS (((uint64_t)1 << HASH_BITS) - 1)

static int64_t float_hash(Object *self)
{
    double v = float_value(self), m;
    int e, sign = 1;
    uint64_t x = 0, y;
    if (isinf(v))
        return v > 0 ? 314159 : -314159;
    if (isnan(v))
        return hash_pointer(self);
    m = frexp(v, &e);
    if (m < 0) {
        sign = -1;
        m = -m;
    }
    while (m) {
        x = ((x << 28) & HASH_MODULUS) | x >> (HASH_BITS - 28);
        m *= 268435456.0;       /* 2**28 */
        e -= 28;
        y = (uint64_t)m;
        m -= (double)y;
        x += y;
        if (x >= HASH_MODULUS)
            x -= HASH_MODULUS;
    }
    e = e >= 0 ? e % HASH_BITS : HASH_BITS - 1 - ((-1 - e) % HASH_BITS);
    x = ((x << e) & HASH_MODULUS) | x >> (HASH_BITS - e);
    x = x * (uint64_t)(int64_t)sign;
    return x == (uint64_t)-1 ? -2 : (int64_t)x;
}

static NumberMethods float_as_number = {
    .nb_add = float_add,
    .nb_subtract = float_sub,
    .nb_multiply = float_mul,
    .nb_remainder = float_rem,
    .nb_power = float_power,
    .nb_negative = float_neg,
    .nb_positive = float_pos,
    .nb_bool = float_bool,
    .nb_floor_divide = float_floor_div,
    .nb_true_divide = float_div,
};

TypeObject Float_Type = {
    .base = { 1, &Type_Type }, .name = "float",
    .dealloc = float_dealloc, .repr = float_repr_slot,
    .as_number = &float_as_number, .richcompare = float_richcompare, .hash = float_hash,
};

#define SLOT(f) { (void (*)(void))f, #f }
const SlotName float_slot_names[] = {
    SLOT(float_dealloc), SLOT(float_repr_slot), SLOT(float_add), SLOT(float_sub),
    SLOT(float_mul), SLOT(float_div), SLOT(float_floor_div), SLOT(float_rem),
    SLOT(float_power), SLOT(float_neg), SLOT(float_pos), SLOT(float_bool),
    SLOT(float_richcompare), SLOT(float_hash),
    { NULL, NULL }
};

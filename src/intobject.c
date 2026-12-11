/* The int and bool types, and their slots.
 *
 * An int is an array of 30-bit digits with the sign in its size (see
 * IntObject in object.h). The arithmetic works on the digits the way it is
 * done by hand in base 10, one column at a time with a carry, in base
 * 2**30: x_add() and x_sub() add and subtract absolute values, x_mul()
 * multiplies them, x_divrem() divides them, and the slots combine those
 * with the signs. The loops follow CPython's Objects/longobject.c, without
 * its faster paths: no Karatsuba multiplication, no separate code for ints
 * of one digit, and no conversions to and from decimal in better than
 * quadratic time.
 *
 * Each binary slot first checks that both operands are ints (bools are
 * ints too) and returns NotImplemented if not, so that binary_op() can try
 * the other operand's type: 1 + 2.5 reaches float_add() that way.
 *
 * bool fills in only &, | and ^, which give a bool when both operands are
 * bools. Every other number slot, and richcompare, it gets from int in
 * type_ready(): True + True is int_add(True, True), which makes the int 2.
 */
#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "object.h"

void (*int_hook)(const IntStep *step);

static void int_step(IntStep s)
{
    if (int_hook)
        int_hook(&s);
}

/* CPython's default for sys.get_int_max_str_digits(): the most decimal
   digits an int may be converted from or to. */
#define MAX_STR_DIGITS 4300

#define DECIMAL_SHIFT 9                 /* 10**9 is the largest power of 10 */
#define DECIMAL_BASE ((digit)1000000000)  /* that fits in a digit */

/* ------------------------------------------------------------ objects */

static int64_t ndigits(const Object *o)
{
    int64_t n = ((const IntObject *)o)->size;
    return n < 0 ? -n : n;
}

static const digit *digits_of(const Object *o)
{
    return ((const IntObject *)o)->digits;
}

static bool is_negative(const Object *o)
{
    return ((const IntObject *)o)->size < 0;
}

static void int_dealloc(Object *self)
{
    if (object_hook)
        object_hook(self, false);
    object_freed(self);
    free(self);
}

/* The small ints, -5 to 1024, made once when minipy starts and shared by
   every computation that comes to one of them, as CPython's small_ints
   array (Include/internal/pycore_runtime_structs.h). They are immortal,
   so the counts of the many references to them are never touched. */
static IntObject small_ints[NSMALLNEGINTS + NSMALLPOSINTS];

void int_small_init(void)
{
    for (int64_t v = -NSMALLNEGINTS; v < NSMALLPOSINTS; v++)
        small_ints[v + NSMALLNEGINTS] = (IntObject){
            .base = STATIC_HEADER(&Int_Type), .size = v < 0 ? -1 : v > 0,
            .digits = { (digit)(v < 0 ? -v : v) } };
}

static bool is_small(int64_t v)
{
    return -NSMALLNEGINTS <= v && v < NSMALLPOSINTS;
}

static Object *small_int(int64_t v)
{
    return &small_ints[v + NSMALLNEGINTS].base;
}

bool int_is_small(const Object *o)
{
    return o >= &small_ints[0].base &&
           o <= &small_ints[NSMALLNEGINTS + NSMALLPOSINTS - 1].base;
}

/* A new int with room for n digits, size n and the digits not yet set.
   It is not an object yet, and not counted as made, until finish(). */
static IntObject *int_alloc(int64_t n)
{
    size_t room = (size_t)(n > 0 ? n : 1);
    IntObject *o = malloc(offsetof(IntObject, digits) + room * sizeof(digit));
    if (!o) {
        perror("minipy");
        exit(2);
    }
    o->size = n;
    o->digits[0] = 0;
    return o;
}

/* Drop leading zero digits, keeping the sign. */
static void int_normalize(IntObject *z)
{
    int64_t n = z->size < 0 ? -z->size : z->size, i = n;
    while (i > 0 && z->digits[i - 1] == 0)
        i--;
    if (i != n)
        z->size = z->size < 0 ? -i : i;
}

/* The digits are written: the int, or, if its value is a small int, that
   one instead, as CPython's maybe_small_long(). */
static Object *finish(IntObject *z)
{
    int_normalize(z);
    if (z->size >= -1 && z->size <= 1) {
        int64_t v = z->size * (int64_t)z->digits[0];
        if (is_small(v)) {
            free(z);
            return small_int(v);
        }
    }
    object_made(&z->base, &Int_Type);
    if (object_hook)
        object_hook(&z->base, true);
    return &z->base;
}

Object *int_new(int64_t value)
{
    if (is_small(value))
        return small_int(value);        /* immortal: no reference to count */
    /* The magnitude as unsigned, so INT64_MIN does not overflow. */
    uint64_t m = value < 0 ? (uint64_t)0 - (uint64_t)value : (uint64_t)value;
    IntObject *z = int_alloc(3);        /* 64 bits fit in three digits */
    int64_t n = 0;
    for (; m; m >>= INT_SHIFT)
        z->digits[n++] = (digit)(m & INT_MASK);
    z->size = value < 0 ? -n : n;
    return finish(z);
}

/* A copy of a with the sign given. */
static Object *int_copy(const Object *a, bool negative)
{
    int64_t n = ndigits(a);
    IntObject *z = int_alloc(n);
    memcpy(z->digits, digits_of(a), (size_t)n * sizeof(digit));
    z->size = negative ? -n : n;
    return finish(z);
}

bool int_as_int64(const Object *o, int64_t *out)
{
    int64_t n = ndigits(o);
    if (n > 3)
        return false;
    uint64_t m = 0;
    for (int64_t i = n; i-- > 0;) {
        if (m >> (64 - INT_SHIFT))
            return false;
        m = m << INT_SHIFT | digits_of(o)[i];
    }
    if (is_negative(o)) {
        if (m > (uint64_t)INT64_MAX + 1)
            return false;
        *out = m == (uint64_t)INT64_MAX + 1 ? INT64_MIN : -(int64_t)m;
    } else {
        if (m > (uint64_t)INT64_MAX)
            return false;
        *out = (int64_t)m;
    }
    return true;
}

/* ---------------------------------------------------- decimal strings */

/* From decimal: nine decimal digits at a time, z = z * 10**9 + chunk, as
   the loop of CPython's long_from_non_binary_base() does for base 10 (in
   3.15 only up to 640 digits; past that it uses _pylong.py). Each step
   multiplies every digit of z, so the whole is quadratic in the length. */
Object *int_from_decimal(const char *s, int len)
{
    bool negative = len > 0 && s[0] == '-';
    if (negative) {
        s++;
        len--;
    }
    while (len > 1 && s[0] == '0') {    /* 007 is not Python, but -0 is */
        s++;
        len--;
    }
    if (len > MAX_STR_DIGITS) {
        err_format("ValueError: Exceeds the limit (%d digits) for integer string "
                   "conversion: value has %d digits; use sys.set_int_max_str_digits() "
                   "to increase the limit", MAX_STR_DIGITS, len);
        return NULL;
    }
    /* Nine decimal digits are less than 30 bits, so each chunk adds at
       most one digit to z. */
    IntObject *z = int_alloc(len / DECIMAL_SHIFT + 2);
    int64_t n = 0;
    int first = len % DECIMAL_SHIFT ? len % DECIMAL_SHIFT : DECIMAL_SHIFT;
    for (int at = 0; at < len;) {
        int k = at == 0 ? first : DECIMAL_SHIFT;
        digit chunk = 0, scale = 1;
        for (int j = 0; j < k; j++) {
            chunk = chunk * 10 + (digit)(s[at + j] - '0');
            scale *= 10;
        }
        twodigits carry = chunk;
        for (int64_t i = 0; i < n; i++) {
            carry += (twodigits)z->digits[i] * scale;
            z->digits[i] = (digit)(carry & INT_MASK);
            carry >>= INT_SHIFT;
        }
        if (carry)
            z->digits[n++] = (digit)carry;
        int_step((IntStep){ .kind = INT_PARSE_CHUNK, .z = z->digits, .nz = n,
                            .carry = chunk, .text = s + at, .text_len = k });
        at += k;
    }
    z->size = negative ? -n : n;
    int_step((IntStep){ .kind = INT_PARSE_END, .z = z->digits, .nz = n,
                        .sign = negative ? -1 : 1 });
    return finish(z);
}

/* To decimal: the digits of a, from the top, folded into an array in base
   10**9: each step multiplies that array by 2**30 and adds the next digit.
   This is the loop of CPython's long_to_decimal_string_internal(). Returns
   a malloc()ed string, with no limit on its length. */
static char *int_to_decimal(const Object *a)
{
    int64_t na = ndigits(a);
    const digit *ad = digits_of(a);
    /* Each 30-bit digit is 9.03 decimal digits, so it adds at most one
       base 10**9 digit, and one more every 100 digits or so. */
    int64_t room = na + na / 32 + 2, nz = 0;
    digit *pout = malloc((size_t)room * sizeof(digit));
    if (!pout) {
        perror("minipy");
        exit(2);
    }
    for (int64_t i = na; i-- > 0;) {
        digit hi = ad[i];
        for (int64_t j = 0; j < nz; j++) {
            twodigits z = (twodigits)pout[j] << INT_SHIFT | hi;
            hi = (digit)(z / DECIMAL_BASE);
            pout[j] = (digit)(z - (twodigits)hi * DECIMAL_BASE);
        }
        while (hi) {
            pout[nz++] = hi % DECIMAL_BASE;
            hi /= DECIMAL_BASE;
        }
        int_step((IntStep){ .kind = INT_DEC_DIGIT, .a = ad, .na = na, .i = i, .z = pout,
                            .nz = nz });
    }
    if (nz == 0)
        pout[nz++] = 0;
    size_t size = (size_t)nz * DECIMAL_SHIFT + 2;
    char *text = malloc(size), *o = text, *end = text + size;
    if (!text) {
        perror("minipy");
        exit(2);
    }
    if (is_negative(a))
        *o++ = '-';
    o += snprintf(o, (size_t)(end - o), "%" PRIu32, pout[nz - 1]);
    for (int64_t j = nz - 1; j-- > 0;)
        o += snprintf(o, (size_t)(end - o), "%09" PRIu32, pout[j]);
    int_step((IntStep){ .kind = INT_DEC_END, .a = ad, .na = na, .z = pout, .nz = nz,
                        .text = text, .text_len = (int)(o - text) });
    free(pout);
    return text;
}

static int int_repr(Object *self, char *buf, size_t size)
{
    char *text = int_to_decimal(self);
    size_t len = strlen(text) - (is_negative(self) ? 1 : 0);
    if (len > MAX_STR_DIGITS) {
        free(text);
        if (size)
            buf[0] = '\0';
        err_format("ValueError: Exceeds the limit (%d digits) for integer string "
                   "conversion; use sys.set_int_max_str_digits() to increase the limit",
                   MAX_STR_DIGITS);
        return -1;
    }
    int n = snprintf(buf, size, "%s", text);
    free(text);
    return n;
}

static int bool_repr(Object *self, char *buf, size_t size)
{
    return snprintf(buf, size, "%s", self == True ? "True" : "False");
}

/* The int as a double. C's strtod() rounds a decimal string correctly, so
   going through the decimal digits gives the nearest double: slow, but
   exact. CPython's PyLong_AsDouble() takes the top bits of the digits
   instead. An int of more than 35 digits (1050 bits) is past the largest
   double, 2**1024 less a little, without converting it. */
bool int_as_double(const Object *o, double *out)
{
    if (ndigits(o) <= 35) {
        char *text = int_to_decimal(o);
        double d = strtod(text, NULL);
        free(text);
        if (d - d == 0) {           /* not inf */
            *out = d;
            return true;
        }
    }
    err_format("OverflowError: int too large to convert to float");
    return false;
}

/* ------------------------------------------- the digits of the values */

/* Compare absolute values: -1, 0 or 1. */
static int x_compare(const Object *a, const Object *b)
{
    int64_t na = ndigits(a), nb = ndigits(b);
    if (na != nb)
        return na < nb ? -1 : 1;
    for (int64_t i = na; i-- > 0;)
        if (digits_of(a)[i] != digits_of(b)[i])
            return digits_of(a)[i] < digits_of(b)[i] ? -1 : 1;
    return 0;
}

/* |a| + |b|: column by column from the lowest digit, with the carry out
   of each column added into the next, as CPython's x_add(). */
static Object *x_add(const Object *a, const Object *b, bool negative)
{
    if (ndigits(a) < ndigits(b)) {
        const Object *t = a;
        a = b;
        b = t;
    }
    int64_t na = ndigits(a), nb = ndigits(b), i;
    const digit *ad = digits_of(a), *bd = digits_of(b);
    IntObject *z = int_alloc(na + 1);
    digit carry = 0;
    int_step((IntStep){ .kind = INT_ADD_START, .a = ad, .na = na, .b = bd, .nb = nb,
                        .z = z->digits, .nz = 0 });
    for (i = 0; i < nb; i++) {
        carry += ad[i] + bd[i];
        z->digits[i] = carry & INT_MASK;
        carry >>= INT_SHIFT;
        int_step((IntStep){ .kind = INT_ADD_DIGIT, .a = ad, .na = na, .b = bd, .nb = nb,
                            .z = z->digits, .nz = i + 1, .i = i, .carry = carry });
    }
    for (; i < na; i++) {
        carry += ad[i];
        z->digits[i] = carry & INT_MASK;
        carry >>= INT_SHIFT;
        int_step((IntStep){ .kind = INT_ADD_DIGIT, .a = ad, .na = na, .b = bd, .nb = nb,
                            .z = z->digits, .nz = i + 1, .i = i, .carry = carry });
    }
    z->digits[i] = carry;
    if (negative)
        z->size = -z->size;
    Object *r = finish(z);      /* z is freed if r is a small int: read r */
    int_step((IntStep){ .kind = INT_ADD_END, .a = ad, .na = na, .b = bd, .nb = nb,
                        .z = digits_of(r), .nz = ndigits(r), .carry = carry });
    return r;
}

/* |a| - |b|, negated if negative: the larger absolute value goes first, so
   the borrow is gone by the top digit. digit is unsigned: a borrow wraps
   it around, and its top bits say there was one, as in CPython's x_sub(). */
static Object *x_sub(const Object *a, const Object *b, bool negative)
{
    int c = x_compare(a, b);
    if (c == 0)
        return int_new(0);
    if (c < 0) {
        const Object *t = a;
        a = b;
        b = t;
        negative = !negative;
    }
    int64_t na = ndigits(a), nb = ndigits(b), i;
    const digit *ad = digits_of(a), *bd = digits_of(b);
    IntObject *z = int_alloc(na);
    digit borrow = 0;
    for (i = 0; i < nb; i++) {
        borrow = ad[i] - bd[i] - borrow;
        z->digits[i] = borrow & INT_MASK;
        borrow >>= INT_SHIFT;
        borrow &= 1;
    }
    for (; i < na; i++) {
        borrow = ad[i] - borrow;
        z->digits[i] = borrow & INT_MASK;
        borrow >>= INT_SHIFT;
        borrow &= 1;
    }
    if (negative)
        z->size = -z->size;
    return finish(z);
}

/* |a| * |b|, the schoolbook way: each digit of a times all of b, added in
   one place further left each time. A digit times a digit plus two more
   digits still fits in twodigits. */
static Object *x_mul(const Object *a, const Object *b, bool negative)
{
    int64_t na = ndigits(a), nb = ndigits(b);
    const digit *ad = digits_of(a), *bd = digits_of(b);
    IntObject *z = int_alloc(na + nb);
    memset(z->digits, 0, (size_t)(na + nb > 0 ? na + nb : 1) * sizeof(digit));
    for (int64_t i = 0; i < na; i++) {
        twodigits carry = 0, f = ad[i];
        for (int64_t j = 0; j < nb; j++) {
            carry += z->digits[i + j] + bd[j] * f;
            z->digits[i + j] = (digit)(carry & INT_MASK);
            carry >>= INT_SHIFT;
        }
        z->digits[i + nb] = (digit)carry;
    }
    if (negative)
        z->size = -z->size;
    return finish(z);
}

/* Shift the m digits of a left by d bits (0 <= d < 30) into z; returns
   the bits shifted out of the top. */
static digit v_lshift(digit *z, const digit *a, int64_t m, int d)
{
    digit carry = 0;
    for (int64_t i = 0; i < m; i++) {
        twodigits acc = (twodigits)a[i] << d | carry;
        z[i] = (digit)(acc & INT_MASK);
        carry = (digit)(acc >> INT_SHIFT);
    }
    return carry;
}

/* ... and right, from the top; returns the bits shifted out of the bottom. */
static digit v_rshift(digit *z, const digit *a, int64_t m, int d)
{
    digit carry = 0, mask = ((digit)1 << d) - 1;
    for (int64_t i = m; i-- > 0;) {
        twodigits acc = (twodigits)carry << INT_SHIFT | a[i];
        carry = (digit)(acc & mask);
        z[i] = (digit)(acc >> d);
    }
    return carry;
}

static int bit_length_digit(digit d)
{
    int n = 0;
    for (; d; d >>= 1)
        n++;
    return n;
}

/* floor(x / 2**30) for a signed x: C leaves >> of a negative number to
   the compiler. */
static int64_t floor_shift(int64_t x)
{
    return x >= 0 ? x >> INT_SHIFT : -1 - ((-1 - x) >> INT_SHIFT);
}

/* |a| = q * |b| + r, with 0 <= r < |b|: long division, one quotient digit
   per step, each guessed from the top two digits of what is left and
   corrected at most twice (Knuth's Algorithm D, as CPython's x_divrem()).
   b is not zero. The results are new non-negative ints. */
static void x_divrem(const Object *a, const Object *b, Object **q, Object **r)
{
    int64_t na = ndigits(a), nb = ndigits(b);
    const digit *ad = digits_of(a), *bd = digits_of(b);
    if (x_compare(a, b) < 0) {
        *q = int_new(0);
        *r = int_copy(a, false);
        return;
    }
    if (nb == 1) {                      /* one digit: as on paper */
        IntObject *z = int_alloc(na);
        twodigits rem = 0;
        for (int64_t i = na; i-- > 0;) {
            rem = rem << INT_SHIFT | ad[i];
            z->digits[i] = (digit)(rem / bd[0]);
            rem %= bd[0];
        }
        *q = finish(z);
        *r = int_new((int64_t)rem);
        return;
    }
    /* Shift both left until the divisor's top digit has its top bit set:
       then a guess from the top digits is never more than 2 too high. */
    int d = INT_SHIFT - bit_length_digit(bd[nb - 1]);
    digit *v = malloc((size_t)(na + 1) * sizeof(digit));
    digit *w = malloc((size_t)nb * sizeof(digit));
    if (!v || !w) {
        perror("minipy");
        exit(2);
    }
    v_lshift(w, bd, nb, d);
    digit top = v_lshift(v, ad, na, d);
    int64_t nv = na;
    if (top != 0 || v[nv - 1] >= w[nb - 1])
        v[nv++] = top;
    int64_t k = nv - nb;                /* quotient digits */
    IntObject *qz = int_alloc(k);
    digit wm1 = w[nb - 1], wm2 = w[nb - 2];
    for (int64_t j = k; j-- > 0;) {
        digit *vk = v + j;
        digit vtop = vk[nb];            /* the top of the window vk[0..nb] */
        twodigits vv = (twodigits)vtop << INT_SHIFT | vk[nb - 1];
        digit qd = (digit)(vv / wm1);
        digit rd = (digit)(vv - (twodigits)wm1 * qd);
        while ((twodigits)wm2 * qd > ((twodigits)rd << INT_SHIFT | vk[nb - 2])) {
            qd--;
            rd += wm1;
            if (rd >= INT_BASE)
                break;
        }
        /* vk -= qd * w, digit by digit, the borrow kept signed. */
        int64_t zhi = 0;
        for (int64_t i = 0; i < nb; i++) {
            int64_t z = (int64_t)vk[i] + zhi - (int64_t)qd * (int64_t)w[i];
            vk[i] = (digit)((uint64_t)z & INT_MASK);
            zhi = floor_shift(z);
        }
        if ((int64_t)vtop + zhi < 0) {  /* qd was one too many: add w back */
            digit carry = 0;
            for (int64_t i = 0; i < nb; i++) {
                carry += vk[i] + w[i];
                vk[i] = carry & INT_MASK;
                carry >>= INT_SHIFT;
            }
            qd--;
        }
        qz->digits[j] = qd;
    }
    IntObject *rz = int_alloc(nb);
    v_rshift(rz->digits, v, nb, d);
    free(v);
    free(w);
    *q = finish(qz);
    *r = finish(rz);
}

/* --------------------------------------------------------- arithmetic */

#define CHECK_BINOP(a, b) \
    if (!is_int(a) || !is_int(b)) return incref(NotImplemented)

/* The signs decide which of |a| + |b| and |a| - |b| to compute, as in
   CPython's long_add(). */
static Object *int_add(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    if (is_negative(v) == is_negative(w))
        return x_add(v, w, is_negative(v));
    return is_negative(v) ? x_sub(w, v, false) : x_sub(v, w, false);
}

static Object *int_sub(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    if (is_negative(v) != is_negative(w))
        return x_add(v, w, is_negative(v));
    return x_sub(v, w, is_negative(v));
}

static Object *int_mul(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    return x_mul(v, w, is_negative(v) != is_negative(w));
}

/* -o, for a result just made, which takes the reference to it: the sign
   of a new object is flipped where it is, but a small int is shared, and
   is swapped for the int of the other sign instead. */
static Object *negated(Object *o)
{
    if (int_is_small(o))
        return int_new(-(int64_t)((IntObject *)o)->size * digits_of(o)[0]);
    ((IntObject *)o)->size = -((IntObject *)o)->size;
    return o;
}

/* Python's // and %: the quotient rounds down, and the remainder has the
   sign of the divisor. x_divrem() rounds toward zero; where the signs
   differ and there is a remainder, step the quotient down by one and the
   remainder over by w. Either result may be NULL if not wanted. */
static bool int_divmod(Object *v, Object *w, Object **div, Object **mod)
{
    if (ndigits(w) == 0) {
        err_format("ZeroDivisionError: division by zero");
        return false;
    }
    Object *q, *r;
    x_divrem(v, w, &q, &r);
    if (is_negative(v) != is_negative(w))
        q = negated(q);
    if (is_negative(v))
        r = negated(r);
    if (ndigits(r) != 0 && is_negative(r) != is_negative(w)) {
        Object *one = int_new(1), *t;
        t = int_sub(q, one);
        decref(q);
        q = t;
        t = int_add(r, w);
        decref(r);
        r = t;
        decref(one);
    }
    if (div)
        *div = q;
    else
        decref(q);
    if (mod)
        *mod = r;
    else
        decref(r);
    return true;
}

static Object *int_floor_divide(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    Object *q;
    return int_divmod(v, w, &q, NULL) ? q : NULL;
}

static Object *int_remainder(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    Object *r;
    return int_divmod(v, w, NULL, &r) ? r : NULL;
}

static int int_compare(const Object *a, const Object *b);
static Object *int_lshift(Object *v, Object *w);

static int64_t bit_length(const Object *a)
{
    int64_t n = ndigits(a);
    return n ? (n - 1) * INT_SHIFT + bit_length_digit(digits_of(a)[n - 1]) : 0;
}

/* |a| * 2**shift, for shift >= 0. */
static Object *abs_shifted(const Object *a, int64_t shift)
{
    Object *m = int_copy(a, false), *s = int_new(shift), *r = int_lshift(m, s);
    decref(m);
    decref(s);
    return r;
}

/* int / int is a float, rounded once from the exact quotient, as CPython's
   long_true_divide() does in outline: shift |v| or |w| so that the integer
   quotient q has 55 or 56 bits, set q's lowest bit if the division left a
   remainder (so that it still rounds the right way), convert q, which C
   does exactly to the nearest double, and scale back by the shift. A
   result small enough to be subnormal (below 2**-1022) is rounded a second
   time by ldexp(); CPython takes care to round it once. */
static Object *int_true_divide(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    if (ndigits(w) == 0) {
        err_format("ZeroDivisionError: division by zero");
        return NULL;
    }
    bool negative = is_negative(v) != is_negative(w);
    if (ndigits(v) == 0)
        return float_new(negative ? -0.0 : 0.0);
    int64_t shift = 55 - (bit_length(v) - bit_length(w));
    if (shift < -1100) {
        err_format("OverflowError: integer division result too large for a float");
        return NULL;
    }
    if (shift > 1200)                   /* far below the smallest double */
        return float_new(negative ? -0.0 : 0.0);
    Object *a = abs_shifted(v, shift > 0 ? shift : 0);
    Object *b = abs_shifted(w, shift < 0 ? -shift : 0);
    Object *q, *r;
    int64_t x;
    x_divrem(a, b, &q, &r);
    int_as_int64(q, &x);                /* 55 or 56 bits */
    if (ndigits(r) != 0)
        x |= 1;
    decref(a);
    decref(b);
    decref(q);
    decref(r);
    double d = ldexp((double)x, (int)-shift);
    if (isinf(d)) {
        err_format("OverflowError: integer division result too large for a float");
        return NULL;
    }
    return float_new(negative ? -d : d);
}

/* Compare the int n with a finite double f exactly: -1, 0 or 1. f is
   m * 2**e for an integer m of at most 53 bits, so both sides can be made
   ints: n against m << e, or n << -e against m. CPython's
   float_richcompare() also compares exactly, by other means. */
int int_compare_double(const Object *n, double f)
{
    int e;
    double fr = frexp(f, &e);           /* f = fr * 2**e, 0.5 <= |fr| < 1 */
    Object *m = int_new((int64_t)ldexp(fr, 53)), *l, *r;
    e -= 53;
    if (e >= 0) {
        l = int_copy(n, is_negative(n));
        r = abs_shifted(m, e);
        if (fr < 0)
            r = negated(r);
    } else {
        l = abs_shifted(n, -e);
        if (is_negative(n))
            l = negated(l);
        r = int_copy(m, is_negative(m));
    }
    int c = int_compare(l, r);
    decref(m);
    decref(l);
    decref(r);
    return c;
}

/* The float slot for **, for a negative exponent (floatobject.c). */
Object *float_power(Object *v, Object *w);

/* Square and multiply, over the bits of w from the lowest. A negative
   power is a float, as in CPython, which hands it to float's pow. */
static Object *int_power(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    if (is_negative(w))
        return float_power(v, w);
    Object *result = int_new(1), *base = incref(v), *t;
    int64_t nw = ndigits(w);
    for (int64_t i = 0; i < nw; i++) {
        digit bits = digits_of(w)[i];
        for (int k = 0; k < INT_SHIFT; k++) {
            if (bits & 1) {
                t = int_mul(result, base);
                decref(result);
                result = t;
            }
            bits >>= 1;
            if (i == nw - 1 && bits == 0)
                break;
            t = int_mul(base, base);
            decref(base);
            base = t;
        }
    }
    decref(base);
    return result;
}

/* The shift count as an int64_t, or an error. */
static bool shift_count(Object *w, int64_t *n)
{
    if (is_negative(w)) {
        err_format("ValueError: negative shift count");
        return false;
    }
    if (!int_as_int64(w, n)) {
        err_format("OverflowError: too many digits in integer");
        return false;
    }
    return true;
}

static Object *int_lshift(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    int64_t n, na = ndigits(v);
    if (na == 0 && !is_negative(w))     /* 0 << n is 0 for any n */
        return int_new(0);
    if (!shift_count(w, &n))
        return NULL;
    int64_t words = n / INT_SHIFT;
    int bits = (int)(n % INT_SHIFT);
    if (words > INT32_MAX) {
        err_format("MemoryError: an int of %" PRId64 " digits", words);
        return NULL;
    }
    IntObject *z = int_alloc(na + words + 1);
    memset(z->digits, 0, (size_t)words * sizeof(digit));
    z->digits[na + words] = v_lshift(z->digits + words, digits_of(v), na, bits);
    if (is_negative(v))
        z->size = -z->size;
    return finish(z);
}

static Object *int_invert(Object *v);

/* Shifting right rounds down: for a negative v, v >> n is ~(~v >> n), and
   ~v = -v - 1 is not negative. */
static Object *int_rshift(Object *v, Object *w)
{
    CHECK_BINOP(v, w);
    int64_t n;
    if (is_negative(w)) {
        err_format("ValueError: negative shift count");
        return NULL;
    }
    if (is_negative(v)) {
        Object *inv = int_invert(v), *s = int_rshift(inv, w), *r;
        decref(inv);
        r = int_invert(s);
        decref(s);
        return r;
    }
    int64_t na = ndigits(v);
    if (!int_as_int64(w, &n) || n / INT_SHIFT >= na)
        return int_new(0);
    int64_t words = n / INT_SHIFT;
    IntObject *z = int_alloc(na - words);
    v_rshift(z->digits, digits_of(v) + words, na - words, (int)(n % INT_SHIFT));
    return finish(z);
}

/* &, | and ^ on two's complement: each operand as n digits, n one more
   than the longer needs, so its top bit is its sign; a negative operand is
   its digits inverted plus one. The result's top bit says whether to turn
   it back the same way. CPython's long_bitwise() also converts negative
   operands to two's complement and the result back. */
static void complement(digit *out, const Object *a, int64_t n)
{
    int64_t na = ndigits(a);
    for (int64_t i = 0; i < n; i++)
        out[i] = i < na ? digits_of(a)[i] : 0;
    if (is_negative(a)) {
        digit carry = 1;
        for (int64_t i = 0; i < n; i++) {
            carry += out[i] ^ INT_MASK;
            out[i] = carry & INT_MASK;
            carry >>= INT_SHIFT;
        }
    }
}

static Object *int_bitwise(Object *v, Object *w, char op)
{
    CHECK_BINOP(v, w);
    int64_t n = (ndigits(v) > ndigits(w) ? ndigits(v) : ndigits(w)) + 1;
    digit *x = malloc((size_t)n * sizeof(digit)), *y = malloc((size_t)n * sizeof(digit));
    if (!x || !y) {
        perror("minipy");
        exit(2);
    }
    complement(x, v, n);
    complement(y, w, n);
    IntObject *z = int_alloc(n);
    for (int64_t i = 0; i < n; i++)
        z->digits[i] = op == '&' ? x[i] & y[i] : op == '|' ? x[i] | y[i] : x[i] ^ y[i];
    free(x);
    free(y);
    if (z->digits[n - 1] >> (INT_SHIFT - 1)) {   /* negative: invert, add one */
        digit carry = 1;
        for (int64_t i = 0; i < n; i++) {
            carry += z->digits[i] ^ INT_MASK;
            z->digits[i] = carry & INT_MASK;
            carry >>= INT_SHIFT;
        }
        z->size = -n;
    }
    return finish(z);
}

static Object *int_and(Object *v, Object *w) { return int_bitwise(v, w, '&'); }
static Object *int_or(Object *v, Object *w) { return int_bitwise(v, w, '|'); }
static Object *int_xor(Object *v, Object *w) { return int_bitwise(v, w, '^'); }

static Object *int_negative(Object *v)
{
    return int_copy(v, !is_negative(v) && ndigits(v) != 0);
}

/* +x is x, but +True is the int 1. */
static Object *int_positive(Object *v)
{
    return v->type == &Int_Type ? incref(v) : int_copy(v, false);
}

/* ~v is -(v + 1). */
static Object *int_invert(Object *v)
{
    Object *one = int_new(1), *s = int_add(v, one), *r = int_negative(s);
    decref(one);
    decref(s);
    return r;
}

static int int_bool(Object *v)
{
    return ndigits(v) != 0;
}

static int int_compare(const Object *a, const Object *b)
{
    if (is_negative(a) != is_negative(b))
        return is_negative(a) ? -1 : 1;
    int c = x_compare(a, b);
    return is_negative(a) ? -c : c;
}

static Object *int_richcompare(Object *v, Object *w, CmpOp op)
{
    CHECK_BINOP(v, w);
    int c = int_compare(v, w);
    switch (op) {
    case CMP_LT: return bool_from(c < 0);
    case CMP_LE: return bool_from(c <= 0);
    case CMP_EQ: return bool_from(c == 0);
    case CMP_NE: return bool_from(c != 0);
    case CMP_GT: return bool_from(c > 0);
    case CMP_GE: return bool_from(c >= 0);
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
    .nb_true_divide = int_true_divide,
};

/* Only &, | and ^: the rest are int's, copied in by type_ready(). */
static NumberMethods bool_as_number = {
    .nb_and = bool_and,
    .nb_xor = bool_xor,
    .nb_or = bool_or,
};

/* Python's hash of a number is its value modulo the prime P = 2**61 - 1,
   with the int's sign, so that equal ints, floats and bools hash alike,
   and -1, which means an error, becomes -2. CPython's long_hash(): taking
   the digits from the top, x * 2**30 modulo P is a rotation of x's 61
   bits by 30. */
#define HASH_BITS 61
#define HASH_MODULUS (((uint64_t)1 << HASH_BITS) - 1)

static int64_t int_hash(Object *self)
{
    int64_t n = ndigits(self);
    const digit *d = digits_of(self);
    uint64_t x = 0;
    for (int64_t i = n; i-- > 0;) {
        x = ((x << INT_SHIFT) & HASH_MODULUS) | x >> (HASH_BITS - INT_SHIFT);
        x += d[i];
        if (x >= HASH_MODULUS)
            x -= HASH_MODULUS;
    }
    int64_t h = is_negative(self) ? -(int64_t)x : (int64_t)x;
    return h == -1 ? -2 : h;
}

TypeObject Int_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "int",
    .dealloc = int_dealloc, .repr = int_repr,
    .as_number = &int_as_number, .richcompare = int_richcompare, .hash = int_hash,
};

/* bool's objects are static: its dealloc is static_dealloc(), not the
   int_dealloc() it would get from int, which would free() True. */
TypeObject Bool_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "bool", .base_type = &Int_Type,
    .dealloc = static_dealloc, .repr = bool_repr, .as_number = &bool_as_number,
};

/* True is the one-digit int 1, False the int 0 with no digit in use. */
IntObject True_Object = { STATIC_HEADER(&Bool_Type), 1, { 1 } };
IntObject False_Object = { STATIC_HEADER(&Bool_Type), 0, { 0 } };

#define SLOT(f) { (void (*)(void))f, #f }
const SlotName int_slot_names[] = {
    SLOT(int_dealloc), SLOT(int_repr), SLOT(bool_repr), SLOT(int_hash),
    SLOT(int_add), SLOT(int_sub), SLOT(int_mul), SLOT(int_remainder), SLOT(int_power),
    SLOT(int_negative), SLOT(int_positive), SLOT(int_bool), SLOT(int_invert),
    SLOT(int_lshift), SLOT(int_rshift), SLOT(int_and), SLOT(int_xor), SLOT(int_or),
    SLOT(int_floor_divide), SLOT(int_true_divide), SLOT(int_richcompare),
    SLOT(bool_and), SLOT(bool_xor), SLOT(bool_or),
    { NULL, NULL }
};

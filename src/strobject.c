/* The str type: an immutable run of Unicode code points, stored as
 * CPython stores a compact str (PEP 393, Objects/unicodeobject.c): the
 * header, then the code points in one block with it, each in 1, 2 or 4
 * bytes, the fewest that hold the largest of them. See object.h.
 *
 * A str never changes once it is filled, so its hash can be computed
 * once and kept: hash is -1 until the first hash() of it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "literal.h"
#include "object.h"

void (*str_hook)(const StrStep *step);

static void str_step(StrStep s)
{
    if (str_hook)
        str_hook(&s);
}

static StrObject *as_str(const Object *o)
{
    return (StrObject *)o;
}

/* An empty str of length code points, each below maxchar + 1, or NULL if
   malloc() fails. The block holds one code point more, a 0, as CPython's
   does, though minipy never reads it. */
static Object *str_alloc(int64_t length, uint32_t maxchar)
{
    uint8_t kind = maxchar < 0x100 ? 1 : maxchar < 0x10000 ? 2 : 4;
    StrObject *s = malloc(sizeof *s + (size_t)(length + 1) * kind);
    if (!s)
        return NULL;
    object_made(&s->base, &Str_Type);
    s->length = length;
    s->hash = -1;
    s->kind = kind;
    s->ascii = maxchar < 0x80;
    s->interned = STR_NOT_INTERNED;
    memset((char *)(s + 1) + length * kind, 0, kind);
    return &s->base;
}

static Object *str_alloc_or_exit(int64_t length, uint32_t maxchar)
{
    Object *s = str_alloc(length, maxchar);
    if (!s) {
        perror("minipy");
        exit(2);
    }
    return s;
}

/* The str is filled: show it to the heap trace. */
static Object *str_done(Object *s)
{
    if (object_hook)
        object_hook(s, true);
    return s;
}

uint32_t str_read(const Object *o, int64_t i)
{
    const void *d = str_data(o);
    switch (as_str(o)->kind) {
    case 1: return ((const uint8_t *)d)[i];
    case 2: return ((const uint16_t *)d)[i];
    default: return ((const uint32_t *)d)[i];
    }
}

static void str_write(Object *o, int64_t i, uint32_t cp)
{
    void *d = str_data(o);
    switch (as_str(o)->kind) {
    case 1: ((uint8_t *)d)[i] = (uint8_t)cp; break;
    case 2: ((uint16_t *)d)[i] = (uint16_t)cp; break;
    default: ((uint32_t *)d)[i] = cp; break;
    }
}

/* The largest code point a str can hold at its kind; CPython's
   PyUnicode_MAX_CHAR_VALUE(). */
static uint32_t max_char(const Object *o)
{
    const StrObject *s = as_str(o);
    return s->ascii ? 0x7F : s->kind == 1 ? 0xFF : s->kind == 2 ? 0xFFFF : 0x10FFFF;
}

/* Copy n code points of from, starting at 0, to to at index at, widening
   them if to's kind is larger. */
static void copy_chars(Object *to, int64_t at, const Object *from, int64_t n)
{
    if (as_str(to)->kind == as_str(from)->kind) {
        memcpy((char *)str_data(to) + at * as_str(to)->kind, str_data(from),
               (size_t)n * as_str(from)->kind);
        return;
    }
    for (int64_t i = 0; i < n; i++)
        str_write(to, at + i, str_read(from, i));
}

/* ------------------------------------------------------------- UTF-8 */

/* One UTF-8 sequence at s; its length. A byte that does not start a
   sequence of the length left stands for itself, as in literal.c. */
static int utf8_next(const unsigned char *s, int64_t left, uint32_t *cp)
{
    int n = s[0] >= 0xF0 ? 4 : s[0] >= 0xE0 ? 3 : s[0] >= 0xC0 ? 2 : 1;
    if (n > left)
        n = 1;
    if (n == 1) {
        *cp = s[0];
        return 1;
    }
    *cp = s[0] & (0x7Fu >> n);
    for (int i = 1; i < n; i++)
        *cp = *cp << 6 | (s[i] & 0x3F);
    return n;
}

/* Two passes, as CPython's decoder makes in effect: the first finds how
   many code points there are and the largest, which fixes the kind; the
   second writes them. */
Object *str_from_utf8(const char *text, int64_t len)
{
    const unsigned char *u = (const unsigned char *)text;
    int64_t n = 0;
    uint32_t cp, maxchar = 0;
    for (int64_t i = 0; i < len; n++) {
        i += utf8_next(u + i, len - i, &cp);
        if (cp > maxchar)
            maxchar = cp;
    }
    Object *s = str_alloc_or_exit(n, maxchar);
    n = 0;
    for (int64_t i = 0; i < len; n++) {
        i += utf8_next(u + i, len - i, &cp);
        str_write(s, n, cp);
    }
    str_done(s);
    str_step((StrStep){ .kind = STR_DECODE, .result = s, .utf8 = text, .utf8_len = len,
                        .maxchar = maxchar });
    return s;
}

static bool is_surrogate(uint32_t cp)
{
    return cp >= 0xD800 && cp <= 0xDFFF;
}

char *str_as_utf8(const Object *o, int64_t *len, bool strict)
{
    int64_t n = as_str(o)->length;
    char *out = malloc((size_t)n * 4 + 1), *p = out;
    if (!out) {
        perror("minipy");
        exit(2);
    }
    for (int64_t i = 0; i < n; i++) {
        uint32_t cp = str_read(o, i);
        if (strict && is_surrogate(cp)) {
            if (cp >= 0xDC80 && cp <= 0xDCFF) {     /* an escaped byte */
                *p++ = (char)(cp - 0xDC00);
                continue;
            }
            free(out);
            err_format("UnicodeEncodeError: 'utf-8' codec can't encode character '\\u%04x' in "
                       "position %lld: surrogates not allowed", (unsigned)cp, (long long)i);
            return NULL;
        }
        if (cp < 0x80) {
            *p++ = (char)cp;
        } else if (cp < 0x800) {
            *p++ = (char)(0xC0 | cp >> 6);
            *p++ = (char)(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            *p++ = (char)(0xE0 | cp >> 12);
            *p++ = (char)(0x80 | (cp >> 6 & 0x3F));
            *p++ = (char)(0x80 | (cp & 0x3F));
        } else {
            *p++ = (char)(0xF0 | cp >> 18);
            *p++ = (char)(0x80 | (cp >> 12 & 0x3F));
            *p++ = (char)(0x80 | (cp >> 6 & 0x3F));
            *p++ = (char)(0x80 | (cp & 0x3F));
        }
    }
    *p = '\0';
    *len = p - out;
    return out;
}

/* -------------------------------------------------------------- slots */

static void interned_remove(Object *s);

static void str_dealloc(Object *self)
{
    if (as_str(self)->interned == STR_INTERNED_MORTAL)
        interned_remove(self);
    if (object_hook)
        object_hook(self, false);
    object_freed(self);
    free(self);
}

static int str_repr_slot(Object *self, char *buf, size_t size)
{
    int64_t len;
    char *text = str_as_utf8(self, &len, false);
    char *r = str_repr(text, (int)len);
    int n = snprintf(buf, size, "%s", r);
    free(r);
    free(text);
    return n;
}

static Object *str_str(Object *self)
{
    return incref(self);
}

static int64_t str_length(Object *self)
{
    return as_str(self)->length;
}

/* ------------------------------------------------------------- hashing */

/* SipHash-1-3, as in CPython's Python/pyhash.c: one round per 8 bytes of
   input and three at the end. The words are read little-endian. */
#define ROTATE(x, b) (uint64_t)(((x) << (b)) | ((x) >> (64 - (b))))
#define HALF_ROUND(a, b, c, d, s, t) \
    a += b;                          \
    c += d;                          \
    b = ROTATE(b, s) ^ a;            \
    d = ROTATE(d, t) ^ c;            \
    a = ROTATE(a, 32);
#define SINGLE_ROUND(v0, v1, v2, v3)   \
    HALF_ROUND(v0, v1, v2, v3, 13, 16); \
    HALF_ROUND(v2, v1, v0, v3, 17, 21);

static uint64_t load_le64(const uint8_t *p, int n)
{
    uint64_t w = 0;
    for (int i = n; i-- > 0;)
        w = w << 8 | p[i];
    return w;
}

static uint64_t siphash13(uint64_t k0, uint64_t k1, const void *src, int64_t size)
{
    const uint8_t *in = src;
    uint64_t b = (uint64_t)size << 56;
    uint64_t v0 = k0 ^ 0x736f6d6570736575ULL;
    uint64_t v1 = k1 ^ 0x646f72616e646f6dULL;
    uint64_t v2 = k0 ^ 0x6c7967656e657261ULL;
    uint64_t v3 = k1 ^ 0x7465646279746573ULL;
    for (; size >= 8; size -= 8, in += 8) {
        uint64_t m = load_le64(in, 8);
        v3 ^= m;
        SINGLE_ROUND(v0, v1, v2, v3);
        v0 ^= m;
    }
    b |= load_le64(in, (int)size);
    v3 ^= b;
    SINGLE_ROUND(v0, v1, v2, v3);
    v0 ^= b;
    v2 ^= 0xff;
    SINGLE_ROUND(v0, v1, v2, v3);
    SINGLE_ROUND(v0, v1, v2, v3);
    SINGLE_ROUND(v0, v1, v2, v3);
    return (v0 ^ v1) ^ (v2 ^ v3);
}

/* The hash of the code points' bytes as stored, as CPython's
   unicode_hash(): so a str hashes differently on a machine that stores
   two-byte code points the other way round. CPython keys SipHash with a
   random secret made at start-up, unless PYTHONHASHSEED says otherwise;
   minipy's key is 0, which is CPython's with PYTHONHASHSEED=0. The empty
   str hashes to 0. */
static int64_t str_hash(Object *self)
{
    StrObject *s = as_str(self);
    if (s->hash != -1) {
        str_step((StrStep){ .kind = STR_HASH, .a = self, .cached = true });
        return s->hash;
    }
    int64_t size = s->length * s->kind, h = 0;
    if (size > 0)
        h = (int64_t)siphash13(0, 0, str_data(self), size);
    if (h == -1)
        h = -2;
    s->hash = h;
    str_step((StrStep){ .kind = STR_HASH, .a = self, .cached = false });
    return h;
}

/* --------------------------------------------------------- interning */

/* The table of interned strs: open addressing on the hash of the code
   points as stored, the str's own hash, in a power-of-two array kept at
   most half full. CPython keeps its interned strs in a dict whose two
   references to each, as key and value, are not counted (intern_common()
   gives them back); minipy's table holds a pointer, and no reference
   either: a mortal interned str is freed by its count, and str_dealloc()
   takes it out of the table. */
static Object **interned;
static int64_t interned_used, interned_size;     /* size: 0 or a power of 2 */

static uint64_t text_hash(const void *data, int64_t size)
{
    return size > 0 ? siphash13(0, 0, data, size) : 0;
}

static uint64_t str_text_hash(const Object *s)
{
    return text_hash(str_data(s), as_str(s)->length * as_str(s)->kind);
}

/* The slot of the interned str with this text (kind bytes per code
   point), or of the empty slot where it would go. */
static int64_t interned_slot(const void *data, int64_t length, uint8_t kind)
{
    uint64_t mask = (uint64_t)interned_size - 1;
    for (uint64_t i = text_hash(data, length * kind) & mask;; i = (i + 1) & mask) {
        Object *t = interned[i];
        if (!t || (as_str(t)->length == length && as_str(t)->kind == kind &&
                   memcmp(str_data(t), data, (size_t)(length * kind)) == 0))
            return (int64_t)i;
    }
}

static void interned_grow(void)
{
    Object **old = interned;
    int64_t old_size = interned_size;
    interned_size = interned_size ? 2 * interned_size : 64;
    interned = calloc((size_t)interned_size, sizeof *interned);
    if (!interned) {
        perror("minipy");
        exit(2);
    }
    for (int64_t i = 0; i < old_size; i++)
        if (old[i]) {
            const StrObject *t = as_str(old[i]);
            interned[interned_slot(str_data(old[i]), t->length, t->kind)] = old[i];
        }
    free(old);
}

/* Take s out, and put back the strs after it that its slot had pushed
   along (deletion from a linear-probing table). */
static void interned_remove(Object *s)
{
    uint64_t mask = (uint64_t)interned_size - 1;
    uint64_t i = str_text_hash(s) & mask;
    while (interned[i] != s)
        i = (i + 1) & mask;
    interned[i] = NULL;
    interned_used--;
    for (i = (i + 1) & mask; interned[i]; i = (i + 1) & mask) {
        Object *t = interned[i];
        interned[i] = NULL;
        interned[interned_slot(str_data(t), as_str(t)->length, as_str(t)->kind)] = t;
    }
}

/* As CPython's immortalize_interned(): the debug build's total stops
   counting the references the str had, since decref() will no longer
   take them away. */
static void immortalize(Object *s)
{
#ifdef REF_DEBUG
    ref_total -= s->refcnt;
#endif
    s->refcnt = IMMORTAL_REFCNT;
    as_str(s)->interned = STR_INTERNED_IMMORTAL;
}

Object *str_intern(Object *s, bool immortal)
{
    StrObject *x = as_str(s);
    if (x->interned == STR_NOT_INTERNED) {
        if (2 * (interned_used + 1) > interned_size)
            interned_grow();
        int64_t i = interned_slot(str_data(s), x->length, x->kind);
        if (interned[i]) {              /* the same text, interned first */
            decref(s);
            s = incref(interned[i]);
        } else {
            interned[i] = s;
            interned_used++;
            x->interned = STR_INTERNED_MORTAL;
        }
    }
    if (immortal && as_str(s)->interned == STR_INTERNED_MORTAL)
        immortalize(s);
    return s;
}

Object *str_intern_utf8(const char *text, int64_t len, bool immortal)
{
    if (interned_size) {
        const unsigned char *u = (const unsigned char *)text;
        bool ascii = true;
        for (int64_t i = 0; i < len && ascii; i++)
            ascii = u[i] < 0x80;
        /* An ASCII text's UTF-8 bytes are its code points as a kind 1
           str stores them, so the table can be searched without a str. */
        if (ascii) {
            Object *t = interned[interned_slot(text, len, 1)];
            if (t) {
                if (immortal && as_str(t)->interned == STR_INTERNED_MORTAL)
                    immortalize(t);
                return incref(t);
            }
        }
    }
    return str_intern(str_from_utf8(text, len), immortal);
}

bool str_is_identifier_like(const char *s, int64_t len)
{
    for (int64_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (!(c == '_' || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
              (c >= 'A' && c <= 'Z')))
            return false;
    }
    return true;
}

void str_interned_clear(void)
{
    for (int64_t i = 0; i < interned_size; i++) {
        Object *t = interned[i];
        if (t && as_str(t)->interned == STR_INTERNED_IMMORTAL)
            str_dealloc(t);
        else if (t)             /* still alive: a leak --refs will report */
            as_str(t)->interned = STR_NOT_INTERNED;
    }
    free(interned);
    interned = NULL;
    interned_used = interned_size = 0;
}

/* --------------------------------------------------------- comparison */

/* Code point by code point, as CPython's unicode_compare(); a str that is
   a prefix of the other is the smaller. */
static int compare(const Object *a, const Object *b)
{
    int64_t na = as_str(a)->length, nb = as_str(b)->length;
    int64_t n = na < nb ? na : nb;
    for (int64_t i = 0; i < n; i++) {
        uint32_t x = str_read(a, i), y = str_read(b, i);
        if (x != y)
            return x < y ? -1 : 1;
    }
    return na < nb ? -1 : na > nb;
}

static bool equal(const Object *a, const Object *b)
{
    const StrObject *x = as_str(a), *y = as_str(b);
    if (x->length != y->length || x->kind != y->kind)
        return false;   /* a kind is the smallest that fits: equal strs have one */
    return memcmp(str_data(a), str_data(b), (size_t)(x->length * x->kind)) == 0;
}

static Object *str_richcompare(Object *v, Object *w, CmpOp op)
{
    if (!is_str(w))
        return incref(NotImplemented);
    if (op == CMP_EQ || op == CMP_NE)
        return bool_from(equal(v, w) == (op == CMP_EQ));
    int c = compare(v, w);
    switch (op) {
    case CMP_LT: return bool_from(c < 0);
    case CMP_LE: return bool_from(c <= 0);
    case CMP_GT: return bool_from(c > 0);
    default: return bool_from(c >= 0);
    }
}

/* ----------------------------------------------------------- sequence */

/* a + b, CPython's PyUnicode_Concat(): the result has the larger of the
   two kinds, so a's code points may be widened on the way. */
static Object *str_concat(Object *a, Object *b)
{
    if (!is_str(b)) {
        err_format("TypeError: can only concatenate str (not \"%s\") to str", b->type->name);
        return NULL;
    }
    int64_t na = as_str(a)->length, nb = as_str(b)->length;
    if (na == 0)
        return incref(b);
    if (nb == 0)
        return incref(a);
    uint32_t ma = max_char(a), mb = max_char(b);
    Object *r = str_alloc(na + nb, ma > mb ? ma : mb);
    if (!r) {
        err_format("MemoryError");
        return NULL;
    }
    copy_chars(r, 0, a, na);
    copy_chars(r, na, b, nb);
    str_done(r);
    str_step((StrStep){ .kind = STR_CONCAT, .a = a, .b = b, .result = r });
    return r;
}

/* s * n: n copies, or the empty str for n <= 0; s itself for n == 1, as
   CPython's unicode_repeat() does. */
static Object *str_repeat(Object *a, int64_t n)
{
    int64_t len = as_str(a)->length;
    if (n == 1)
        return incref(a);
    if (n <= 0 || len == 0)
        return str_done(str_alloc_or_exit(0, 0));
    if (len > INT64_MAX / n) {
        err_format("OverflowError: repeated string is too long");
        return NULL;
    }
    uint8_t kind = as_str(a)->kind;
    if (len * n > (INT64_MAX - (int64_t)sizeof(StrObject)) / kind - 1) {
        err_format("MemoryError");
        return NULL;
    }
    Object *r = str_alloc(len * n, max_char(a));
    if (!r) {
        err_format("MemoryError");
        return NULL;
    }
    for (int64_t i = 0; i < n; i++)
        memcpy((char *)str_data(r) + i * len * kind, str_data(a), (size_t)(len * kind));
    return str_done(r);
}

/* s[i]: a new str of the one code point; i counts from the end if it is
   negative. CPython's unicode_subscript() also takes slices. */
static Object *str_subscript(Object *self, Object *key)
{
    int64_t i, len = as_str(self)->length;
    if (!is_int(key)) {
        err_format("TypeError: string indices must be integers, not '%s'", key->type->name);
        return NULL;
    }
    if (!index_value(key, &i, "IndexError"))
        return NULL;
    if (i < 0)
        i += len;
    if (i < 0 || i >= len) {
        err_format("IndexError: string index out of range");
        return NULL;
    }
    uint32_t cp = str_read(self, i);
    Object *r = str_alloc_or_exit(1, cp);
    str_write(r, 0, cp);
    return str_done(r);
}

/* sub in s: whether sub occurs in s, code point by code point. CPython's
   PyUnicode_Contains() searches with a faster algorithm (stringlib's
   fastsearch); this one tries every position. */
static int str_contains(Object *self, Object *sub)
{
    if (!is_str(sub)) {
        err_format("TypeError: 'in <string>' requires string as left operand, not %s",
                   sub->type->name);
        return -1;
    }
    int64_t n = as_str(self)->length, m = as_str(sub)->length;
    for (int64_t i = 0; i + m <= n; i++) {
        int64_t j = 0;
        while (j < m && str_read(self, i + j) == str_read(sub, j))
            j++;
        if (j == m)
            return 1;
    }
    return 0;
}

static SequenceMethods str_as_sequence = {
    .sq_length = str_length,
    .sq_concat = str_concat,
    .sq_repeat = str_repeat,
    .sq_contains = str_contains,
};

TypeObject Str_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "str",
    .dealloc = str_dealloc, .repr = str_repr_slot, .str = str_str,
    .as_sequence = &str_as_sequence,
    .subscript = str_subscript, .richcompare = str_richcompare, .hash = str_hash,
};

#define SLOT(f) { (void (*)(void))f, #f }
const SlotName str_slot_names[] = {
    SLOT(str_dealloc), SLOT(str_repr_slot), SLOT(str_str), SLOT(str_length),
    SLOT(str_concat), SLOT(str_repeat), SLOT(str_subscript), SLOT(str_richcompare),
    SLOT(str_hash), SLOT(str_contains),
    { NULL, NULL }
};

/* Literals. See literal.h. */
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "literal.h"

/* ------------------------------------------------------------ strings */

static int hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Append code point cp as UTF-8 (surrogates too, as CPython's str can hold
   them; they only ever come back out through str_repr). */
static char *put_utf8(char *o, unsigned cp)
{
    if (cp < 0x80) {
        *o++ = (char)cp;
    } else if (cp < 0x800) {
        *o++ = (char)(0xC0 | cp >> 6);
        *o++ = (char)(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        *o++ = (char)(0xE0 | cp >> 12);
        *o++ = (char)(0x80 | (cp >> 6 & 0x3F));
        *o++ = (char)(0x80 | (cp & 0x3F));
    } else {
        *o++ = (char)(0xF0 | cp >> 18);
        *o++ = (char)(0x80 | (cp >> 12 & 0x3F));
        *o++ = (char)(0x80 | (cp >> 6 & 0x3F));
        *o++ = (char)(0x80 | (cp & 0x3F));
    }
    return o;
}

/* The escapes of Python's string literals, as CPython's
   _PyUnicode_DecodeUnicodeEscapeInternal2 reads them, except \N{...}. An
   unknown escape such as \d is kept as written; CPython keeps it too, with
   a SyntaxWarning that minipy does not print. Every escape is at least as
   long as the bytes it stands for, so the value fits in len bytes. */
const char *decode_string(Arena *a, const char *text, int len, char **out, int *out_len)
{
    const char *p = text + 1, *end = text + len - 1;     /* inside the quotes */
    char *buf = arena_alloc(a, (size_t)len + 1);
    char *o = buf;

    while (p < end) {
        if (*p != '\\') {
            *o++ = *p++;
            continue;
        }
        p++;                    /* the tokenizer guarantees a character here */
        char c = *p++;
        unsigned cp;
        int digits;
        switch (c) {
        case '\\': *o++ = '\\'; break;
        case '\'': *o++ = '\''; break;
        case '"': *o++ = '"'; break;
        case 'a': *o++ = '\a'; break;
        case 'b': *o++ = '\b'; break;
        case 'f': *o++ = '\f'; break;
        case 'n': *o++ = '\n'; break;
        case 'r': *o++ = '\r'; break;
        case 't': *o++ = '\t'; break;
        case 'v': *o++ = '\v'; break;
        case '0': case '1': case '2': case '3':
        case '4': case '5': case '6': case '7':
            cp = (unsigned)(c - '0');
            for (int i = 0; i < 2 && p < end && *p >= '0' && *p <= '7'; i++)
                cp = cp * 8 + (unsigned)(*p++ - '0');
            o = put_utf8(o, cp);
            break;
        case 'x': case 'u': case 'U':
            digits = c == 'x' ? 2 : c == 'u' ? 4 : 8;
            cp = 0;
            for (int i = 0; i < digits; i++) {
                if (p >= end || hex_value(*p) < 0)
                    return c == 'x' ? "truncated \\xXX escape"
                         : c == 'u' ? "truncated \\uXXXX escape" : "truncated \\UXXXXXXXX escape";
                cp = cp * 16 + (unsigned)hex_value(*p++);
            }
            if (cp > 0x10FFFF)
                return "illegal Unicode character";
            o = put_utf8(o, cp);
            break;
        case 'N':
            return "\\N{...} escapes are not supported";
        default:
            *o++ = '\\';
            *o++ = c;
        }
    }
    *out = buf;
    *out_len = (int)(o - buf);
    return NULL;
}

/* Whether repr() shows a non-ASCII character as it is. Python asks the
   Unicode database (str.isprintable); minipy knows only the Latin-1 range
   exactly, plus the common invisible characters above it, and calls every
   other character printable. */
static bool printable(unsigned cp)
{
    if (cp < 0x100)
        return cp > 0xA0 && cp != 0xAD;
    if ((cp >= 0x2000 && cp <= 0x200F) || (cp >= 0x2028 && cp <= 0x202F) ||
        (cp >= 0x205F && cp <= 0x206F) || cp == 0x3000 || cp == 0xFEFF ||
        (cp >= 0xD800 && cp <= 0xF8FF) || (cp >= 0xFFF9 && cp <= 0xFFFB) ||
        cp == 0xFFFE || cp == 0xFFFF || cp >= 0xF0000)
        return false;
    return true;
}

/* One UTF-8 sequence starting at s; returns its length (1 for a stray byte,
   which then stands for itself). */
static int get_utf8(const unsigned char *s, int left, unsigned *cp)
{
    int n = s[0] >= 0xF0 ? 4 : s[0] >= 0xE0 ? 3 : s[0] >= 0xC0 ? 2 : 1;
    if (n > left)
        n = 1;
    if (n == 1) {
        *cp = s[0];
        return 1;
    }
    *cp = s[0] & (0x7F >> n);
    for (int i = 1; i < n; i++)
        *cp = *cp << 6 | (s[i] & 0x3F);
    return n;
}

/* repr() of a str: single quotes unless the text has a ' and no ", and
   escapes for the quote, backslash and unprintable characters. */
char *str_repr(const char *s, int len)
{
    const unsigned char *u = (const unsigned char *)s;
    char quote = memchr(s, '\'', (size_t)len) && !memchr(s, '"', (size_t)len) ? '"' : '\'';
    char *out = malloc((size_t)len * 10 + 3), *o = out;
    if (!out) {
        perror("minipy");
        exit(2);
    }
    *o++ = quote;
    for (int i = 0; i < len;) {
        unsigned cp;
        int n = get_utf8(u + i, len - i, &cp);
        if (cp == (unsigned char)quote || cp == '\\') {
            *o++ = '\\';
            *o++ = (char)cp;
        } else if (cp == '\t' || cp == '\n' || cp == '\r') {
            *o++ = '\\';
            *o++ = cp == '\t' ? 't' : cp == '\n' ? 'n' : 'r';
        } else if (cp < 0x20 || cp == 0x7F) {
            o += snprintf(o, 11, "\\x%02x", cp);
        } else if (cp < 0x7F || printable(cp)) {
            memcpy(o, s + i, (size_t)n);
            o += n;
        } else if (cp < 0x100) {
            o += snprintf(o, 11, "\\x%02x", cp);
        } else if (cp < 0x10000) {
            o += snprintf(o, 11, "\\u%04x", cp);
        } else {
            o += snprintf(o, 11, "\\U%08x", cp);
        }
        i += n;
    }
    *o++ = quote;
    *o = '\0';
    return out;
}

/* ------------------------------------------------------------- floats */

/* repr() of a float: the shortest digits that read back as the same
   double, then Python's layout (Python/pystrtod.c, format code 'r'): an
   exponent when the decimal point would sit more than 16 places right of
   the first digit or more than 4 left of it, otherwise plain digits with
   at least one after the point. */
void float_repr(char *buf, size_t size, double x)
{
    if (isnan(x)) {
        snprintf(buf, size, "nan");
        return;
    }
    if (isinf(x)) {
        snprintf(buf, size, x > 0 ? "inf" : "-inf");
        return;
    }
    if (x == 0) {
        snprintf(buf, size, signbit(x) ? "-0.0" : "0.0");
        return;
    }
    /* For each number of significant digits from 1, the nearest decimal
       of that length, printed by C; the first that strtod() reads back as
       x wins. If the nearest does not, its neighbour on x's side still
       can, and Python's repr takes that one: the shortest string that
       reads back, not the shortest correctly rounded one. The value is
       mant * 10**exp10. */
    bool neg = x < 0;
    double ax = fabs(x);
    char e[40];
    unsigned long long mant = 0;
    int exp10 = 0;
    for (int prec = 1; prec <= 17; prec++) {
        snprintf(e, sizeof e, "%.*e", prec - 1, ax);
        const char *p = e;
        mant = 0;
        for (; *p != 'e'; p++)
            if (*p != '.')
                mant = mant * 10 + (unsigned)(*p - '0');
        exp10 = atoi(p + 1) - (prec - 1);
        double back = strtod(e, NULL);
        if (back == ax)
            break;
        unsigned long long next = back < ax ? mant + 1 : mant - 1;
        snprintf(e, sizeof e, "%llue%d", next, exp10);
        if (strtod(e, NULL) == ax) {
            mant = next;
            break;
        }
    }
    char digits[24];
    int nd = snprintf(digits, sizeof digits, "%llu", mant);
    int decpt = nd + exp10;         /* digits before the decimal point */
    while (nd > 1 && digits[nd - 1] == '0')
        nd--;
    digits[nd] = '\0';

    char *o = buf;
    char *stop = buf + size;
    if (neg)
        o += snprintf(o, (size_t)(stop - o), "-");
    if (decpt <= -4 || decpt > 16) {
        o += snprintf(o, (size_t)(stop - o), "%c", digits[0]);
        if (nd > 1)
            o += snprintf(o, (size_t)(stop - o), ".%s", digits + 1);
        snprintf(o, (size_t)(stop - o), "e%+.02d", decpt - 1);
    } else if (decpt <= 0) {
        o += snprintf(o, (size_t)(stop - o), "0.");
        for (int i = decpt; i < 0; i++)
            o += snprintf(o, (size_t)(stop - o), "0");
        snprintf(o, (size_t)(stop - o), "%s", digits);
    } else if (decpt >= nd) {
        o += snprintf(o, (size_t)(stop - o), "%s", digits);
        for (int i = nd; i < decpt; i++)
            o += snprintf(o, (size_t)(stop - o), "0");
        snprintf(o, (size_t)(stop - o), ".0");
    } else {
        snprintf(o, (size_t)(stop - o), "%.*s.%s", decpt, digits, digits + decpt);
    }
}

/* --trace-str: see utrace.h. This file only draws: the str code calls it
 * through str_hook, the objects through object_hook, which this file uses
 * to number the strs, and the evaluator through its own hook, which it
 * uses only to know the line.
 */
#include <inttypes.h>
#include <string.h>

#include "utrace.h"
#include "trace.h"

static UTrace *tracing;         /* the hooks have no context argument */

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

/* "Line 2, t = s + " ≈ π": " */
static int line_prefix(UTrace *tr, char *buf, size_t size)
{
    if (!tr->stmt)
        return snprintf(buf, size, "%s", "");
    int line = tr->stmt->pos.lineno;
    const char *s = tr->src;
    for (int i = 1; i < line && *s; s++)
        if (*s == '\n')
            i++;
    while (*s == ' ')
        s++;
    const char *e = strchr(s, '\n');
    int len = (int)((e ? e : s + strlen(s)) - s);
    return snprintf(buf, size, "Line %d, %.*s: ", line, len, s);
}

/* The number a str is drawn with: the order it was made in. */
static int number(UTrace *tr, const Object *o)
{
    for (int i = tr->nstrs; i-- > 0;)
        if (tr->strs[i] == o)
            return i + 1;
    return 0;
}

static void on_object(Object *o, bool made)
{
    UTrace *tr = tracing;
    if (!made || !is_str(o))
        return;
    for (int i = 0; i < tr->nstrs; i++)     /* a freed str's address, reused */
        if (tr->strs[i] == o)
            tr->strs[i] = NULL;
    if (tr->nstrs < UTRACE_STRS)
        tr->strs[tr->nstrs++] = o;
}

/* A code point as the widget shows it above its cell. */
static void glyph(char *buf, size_t size, uint32_t cp)
{
    if (cp == ' ') {
        snprintf(buf, size, "\xe2\x90\xa3");    /* U+2423, the visible space */
        return;
    }
    if (cp < 0x20 || cp == 0x7F || (cp >= 0xD800 && cp <= 0xDFFF)) {
        snprintf(buf, size, "U+%04X", (unsigned)cp);
        return;
    }
    char *p = buf;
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
    *p = '\0';
}

static void begin_frame(UTrace *tr, const char *caption)
{
    fputs(tr->frames++ ? ",\n" : "", tr->out);
    fputs("{\"caption\": ", tr->out);
    json_cstr(tr->out, caption);
    fputs(",\n \"rows\": [", tr->out);
}

static void end_frame(UTrace *tr)
{
    fputs("]}", tr->out);
}

/* A str: its header fields, then a cell per code point, kind bytes wide,
   showing the code point in hex as stored. mark marks the cells (all of
   them, "on" or "new"), and hash_mark the hash field. */
static void str_row(UTrace *tr, bool first, const char *label, const Object *o,
                    const char *mark, const char *hash_mark)
{
    const StrObject *s = (const StrObject *)o;
    char buf[64], sub[48];
    FILE *out = tr->out;
    snprintf(sub, sizeof sub, "str #%d", number(tr, o));
    fputs(first ? "{\"label\": " : ",\n   {\"label\": ", out);
    json_cstr(out, label);
    fputs(", \"sub\": ", out);
    json_cstr(out, sub);
    fprintf(out, ", \"fields\": [{\"n\": \"refcnt\", \"v\": \"%" PRId64 "\"}, "
            "{\"n\": \"type\", \"v\": \"str\"}, {\"n\": \"length\", \"v\": \"%" PRId64 "\"}, "
            "{\"n\": \"hash\", \"v\": \"%" PRId64 "\"%s%s%s}, "
            "{\"n\": \"kind\", \"v\": \"%d\"}, {\"n\": \"ascii\", \"v\": \"%d\"}]",
            o->refcnt, s->length, s->hash, hash_mark ? ", \"c\": \"" : "",
            hash_mark ? hash_mark : "", hash_mark ? "\"" : "", s->kind, s->ascii);
    fputs(", \"cells\": [", out);
    for (int64_t i = 0; i < s->length; i++) {
        uint32_t cp = str_read(o, i);
        snprintf(buf, sizeof buf, "%0*" PRIX32, s->kind * 2, cp);
        fprintf(out, "%s{\"t\": \"%s\", \"w\": %d, \"ch\": ", i ? ", " : "", buf, s->kind);
        glyph(buf, sizeof buf, cp);
        json_cstr(out, buf);
        if (mark)
            fprintf(out, ", \"c\": \"%s\"", mark);
        fputc('}', out);
    }
    fputs("]}", out);
}

/* The UTF-8 text a str was read from: a cell per code point, as wide as
   its bytes, the largest code point's marked. */
static void utf8_row(UTrace *tr, const char *text, int64_t len, uint32_t maxchar)
{
    FILE *out = tr->out;
    const unsigned char *u = (const unsigned char *)text;
    char sub[48], buf[32];
    snprintf(sub, sizeof sub, "UTF-8, %" PRId64 " byte%s", len, len == 1 ? "" : "s");
    fputs("{\"label\": \"text\", \"sub\": ", out);
    json_cstr(out, sub);
    fputs(", \"cells\": [", out);
    bool marked = false;
    for (int64_t i = 0; i < len;) {
        int n = u[i] >= 0xF0 ? 4 : u[i] >= 0xE0 ? 3 : u[i] >= 0xC0 ? 2 : 1;
        if (n > len - i)
            n = 1;
        uint32_t cp = n == 1 ? u[i] : u[i] & (0x7Fu >> n);
        int used = 0;
        for (int k = 0; k < n; k++) {
            if (k)
                cp = cp << 6 | (u[i + k] & 0x3F);
            used += snprintf(buf + used, sizeof buf - (size_t)used, "%s%02X", k ? " " : "",
                             u[i + k]);
        }
        fprintf(out, "%s{\"t\": \"%s\", \"w\": %d, \"ch\": ", i ? ", " : "", buf, n);
        glyph(buf, sizeof buf, cp);
        json_cstr(out, buf);
        if (cp == maxchar && !marked) {
            fputs(", \"c\": \"on\"", out);
            marked = true;
        }
        fputc('}', out);
        i += n;
    }
    fputs("]}", out);
}

static const char *kind_words(int kind)
{
    return kind == 1 ? "one byte" : kind == 2 ? "two bytes" : "four bytes";
}

static void on_str(const StrStep *s)
{
    UTrace *tr = tracing;
    char text[900];
    int n = line_prefix(tr, text, sizeof text);
    char *t = text + n;
    size_t room = sizeof text - (size_t)n;
    switch (s->kind) {
    case STR_DECODE: {
        const StrObject *r = (const StrObject *)s->result;
        const char *range = r->ascii ? "below 128, so the str is ASCII and takes one byte "
                                       "per code point"
                            : r->kind == 1 ? "between 128 and 255: one byte per code point"
                            : r->kind == 2 ? "between 256 and 65535: two bytes per code point"
                                           : "above 65535: four bytes per code point";
        if (r->length == 0)
            snprintf(t, room, "str_from_utf8() reads no bytes: the new str is empty.");
        else
            snprintf(t, room, "str_from_utf8() reads %" PRId64 " byte%s of UTF-8 as %" PRId64
                     " code point%s. The largest is U+%04" PRIX32 ", %s. It allocates the "
                     "header and %" PRId64 " byte%s in one block and writes the code points "
                     "in; hash is -1, not computed yet.",
                     s->utf8_len, s->utf8_len == 1 ? "" : "s", r->length,
                     r->length == 1 ? "" : "s", s->maxchar, range, r->length * r->kind,
                     r->length * r->kind == 1 ? "" : "s");
        begin_frame(tr, text);
        utf8_row(tr, s->utf8, s->utf8_len, s->maxchar);
        str_row(tr, false, "new", s->result, "new", NULL);
        end_frame(tr);
        return;
    }
    case STR_CONCAT: {
        const StrObject *a = (const StrObject *)s->a, *b = (const StrObject *)s->b,
                        *r = (const StrObject *)s->result;
        if (a->kind == b->kind)
            snprintf(t, room, "str_concat() joins %" PRId64 " and %" PRId64 " code points. Both "
                     "take %s each, so the new str does too, and each part is copied as it is.",
                     a->length, b->length, kind_words(r->kind));
        else
            snprintf(t, room, "str_concat() joins %" PRId64 " and %" PRId64 " code points. The "
                     "new str takes the larger kind, %s per code point, so the %s part, at %s "
                     "each, is widened code point by code point as it is copied; the other is "
                     "copied as it is.", a->length, b->length, kind_words(r->kind),
                     a->kind < b->kind ? "left" : "right",
                     kind_words(a->kind < b->kind ? a->kind : b->kind));
        begin_frame(tr, text);
        str_row(tr, true, "left", s->a, "on", NULL);
        str_row(tr, false, "right", s->b, "on", NULL);
        str_row(tr, false, "new", s->result, "new", NULL);
        end_frame(tr);
        return;
    }
    case STR_HASH: {
        const StrObject *a = (const StrObject *)s->a;
        if (s->cached)
            snprintf(t, room, "hash() of str #%d: its hash field is not -1, so str_hash() "
                     "returns it, %" PRId64 ", without reading a code point.",
                     number(tr, s->a), a->hash);
        else
            snprintf(t, room, "hash() of str #%d: its hash field is -1, so str_hash() runs "
                     "SipHash-1-3 over the %" PRId64 " bytes of its code points as stored "
                     "(%" PRId64 " x %d) and keeps the result in the field: %" PRId64 ".",
                     number(tr, s->a), a->length * a->kind, a->length, a->kind, a->hash);
        begin_frame(tr, text);
        str_row(tr, true, "hashed", s->a, s->cached ? NULL : "on", s->cached ? "on" : "new");
        end_frame(tr);
        return;
    }
    }
}

void utrace_begin(UTrace *tr, FILE *out, const char *src)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    tracing = tr;
    str_hook = on_str;
    object_hook = on_object;
    fputs("{\"frames\": [\n", out);
}

void utrace_eval_step(void *ctx, const Eval *ev, const EStep *s)
{
    UTrace *tr = ctx;
    (void)ev;
    if (s->kind == ESTEP_CALL && s->stmt)
        tr->stmt = s->stmt;
}

void utrace_end(UTrace *tr, const Eval *ev)
{
    (void)ev;
    fputs("\n]}\n", tr->out);
    str_hook = NULL;
    object_hook = NULL;
    tracing = NULL;
}

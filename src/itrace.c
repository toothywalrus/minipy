/* --trace-int: see itrace.h. This file only draws: the int code calls it
 * through int_hook, and the evaluator through its own hook, which this
 * file uses only to know the line.
 */
#include <inttypes.h>
#include <string.h>

#include "itrace.h"
#include "trace.h"

static ITrace *tracing;         /* int_hook has no context argument */

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

/* "Line 2, print(a + 1): " */
static int line_prefix(ITrace *tr, char *buf, size_t size)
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

/* What a row marks: the cell at index on, or every cell (-2), or none (-1). */
typedef struct {
    const char *label, *sub;
    const digit *d;
    int64_t n;
    int64_t on;
    const char *mark;           /* "on" or "new" */
    int64_t pad;                /* show cells up to this many, "?" past n */
} Row;

static void row(FILE *out, bool first, Row r)
{
    fputs(first ? "{\"label\": " : ",\n   {\"label\": ", out);
    json_cstr(out, r.label);
    fputs(", \"sub\": ", out);
    json_cstr(out, r.sub);
    fputs(", \"cells\": [", out);
    int64_t n = r.pad > r.n ? r.pad : r.n;
    for (int64_t i = 0; i < n; i++) {
        if (i >= r.n) {
            fprintf(out, "%s{\"t\": \"\"}", i ? ", " : "");
            continue;
        }
        fprintf(out, "%s{\"t\": \"%" PRIu32 "\"", i ? ", " : "", r.d[i]);
        if (r.on == -2 || r.on == i)
            fprintf(out, ", \"c\": \"%s\"", r.mark ? r.mark : "on");
        fputc('}', out);
    }
    fputs("]}", out);
}

static void begin_frame(ITrace *tr, const char *caption)
{
    fputs(tr->frames++ ? ",\n" : "", tr->out);
    fputs("{\"caption\": ", tr->out);
    json_cstr(tr->out, caption);
    fputs(",\n \"rows\": [", tr->out);
}

static void end_frame(ITrace *tr, const char *note, bool note_new)
{
    fputs("]", tr->out);
    if (note) {
        fputs(",\n \"notes\": [{\"t\": ", tr->out);
        json_cstr(tr->out, note);
        fputs(note_new ? ", \"c\": \"new\"}]" : "}]", tr->out);
    }
    fputs("}", tr->out);
}

/* "1023 * 2**60 + 1073741823 * 2**30 + 1073741823" */
static void as_sum(char *buf, size_t size, const digit *d, int64_t n)
{
    size_t used = 0;
    buf[0] = '\0';
    for (int64_t i = n; i-- > 0 && used < size;) {
        if (i > 0)
            used += (size_t)snprintf(buf + used, size - used, "%" PRIu32 " * 2**%" PRId64 " + ",
                                     d[i], i * INT_SHIFT);
        else
            used += (size_t)snprintf(buf + used, size - used, "%" PRIu32, d[i]);
    }
}

static void on_int(const IntStep *s)
{
    ITrace *tr = tracing;
    char text[700], sub[60], sum[300], note[80];
    int n = line_prefix(tr, text, sizeof text);
    char *t = text + n;
    size_t room = sizeof text - (size_t)n;
    switch (s->kind) {
    case INT_PARSE_CHUNK:
        if (tr->chunks++ == 0)
            snprintf(t, room, "int_from_decimal() reads the literal nine decimal digits at a "
                     "time, so that each chunk fits in a digit. It starts with the %d digit%s "
                     "left over at the front, %.*s: z = %.*s.", s->text_len,
                     s->text_len == 1 ? "" : "s", s->text_len, s->text, s->text_len, s->text);
        else
            snprintf(t, room, "The next nine decimal digits, %.*s: every digit of z is "
                     "multiplied by 10**9, the chunk is added at the bottom, and the carry out "
                     "of each digit goes into the next one up. z now has %" PRId64 " digit%s.",
                     s->text_len, s->text, s->nz, s->nz == 1 ? "" : "s");
        begin_frame(tr, text);
        snprintf(sub, sizeof sub, "%" PRId64 " digit%s", s->nz, s->nz == 1 ? "" : "s");
        row(tr->out, true, (Row){ "z", sub, s->z, s->nz, -2, "new", 0 });
        snprintf(note, sizeof note, "chunk %" PRIu64, (uint64_t)s->carry);
        end_frame(tr, note, false);
        return;
    case INT_PARSE_END:
        tr->chunks = 0;
        as_sum(sum, sizeof sum, s->z, s->nz);
        snprintf(t, room, "The literal's int has %" PRId64 " digit%s, the least significant "
                 "first: its value is %s.", s->nz, s->nz == 1 ? "" : "s",
                 s->nz ? sum : "0");
        begin_frame(tr, text);
        snprintf(sub, sizeof sub, "size %" PRId64, s->nz * s->sign);
        row(tr->out, true, (Row){ "int", sub, s->z, s->nz, -1, NULL, 0 });
        end_frame(tr, NULL, false);
        return;
    case INT_ADD_START:
        tr->carry = 0;
        snprintf(t, room, "x_add() adds the absolute values of its operands, a and b, column "
                 "by column from digit 0. a is the longer, with %" PRId64 " digit%s, so the "
                 "result z gets room for %" PRId64 ": one more, for a carry out of the top.",
                 s->na, s->na == 1 ? "" : "s", s->na + 1);
        begin_frame(tr, text);
        snprintf(sub, sizeof sub, "%" PRId64 " digit%s", s->na, s->na == 1 ? "" : "s");
        row(tr->out, true, (Row){ "a", sub, s->a, s->na, -1, NULL, s->na + 1 });
        snprintf(sub, sizeof sub, "%" PRId64 " digit%s", s->nb, s->nb == 1 ? "" : "s");
        row(tr->out, false, (Row){ "b", sub, s->b, s->nb, -1, NULL, s->na + 1 });
        snprintf(sub, sizeof sub, "room for %" PRId64, s->na + 1);
        row(tr->out, false, (Row){ "z", sub, s->z, 0, -1, NULL, s->na + 1 });
        end_frame(tr, "carry 0", false);
        return;
    case INT_ADD_DIGIT: {
        twodigits in = tr->carry, total = (twodigits)s->z[s->i] + (s->carry << INT_SHIFT);
        if (s->i < s->nb)
            n = snprintf(t, room, "Column %" PRId64 ": %" PRIu32 " + %" PRIu32 " + carry %"
                         PRIu64 " = %" PRIu64, s->i, s->a[s->i], s->b[s->i], (uint64_t)in,
                         (uint64_t)total);
        else
            n = snprintf(t, room, "Column %" PRId64 ": b has no digit here, so %" PRIu32
                         " + carry %" PRIu64 " = %" PRIu64, s->i, s->a[s->i], (uint64_t)in,
                         (uint64_t)total);
        if (s->carry)
            snprintf(t + n, room - (size_t)n, ", which is 2**30 or more: z[%" PRId64 "] keeps "
                     "the low 30 bits, %" PRIu32 ", and the carry into the next column is %"
                     PRIu64 ".", s->i, s->z[s->i], (uint64_t)s->carry);
        else
            snprintf(t + n, room - (size_t)n, ", which fits in a digit: z[%" PRId64 "] = %"
                     PRIu32 ", and the carry is 0.", s->i, s->z[s->i]);
        tr->carry = s->carry;
        begin_frame(tr, text);
        row(tr->out, true, (Row){ "a", "", s->a, s->na, s->i, "on", s->na + 1 });
        row(tr->out, false, (Row){ "b", "", s->b, s->nb, s->i, "on", s->na + 1 });
        row(tr->out, false, (Row){ "z", "", s->z, s->nz, s->i, "new", s->na + 1 });
        snprintf(note, sizeof note, "carry %" PRIu64, (uint64_t)s->carry);
        end_frame(tr, note, s->carry != in);
        return;
    }
    case INT_ADD_END:
        if (s->nz <= s->na)
            snprintf(t, room, "The carry out of the top column is %" PRIu64 ", so z[%" PRId64
                     "] is 0, and int_normalize() drops it: z has %" PRId64 " digit%s.",
                     (uint64_t)s->carry, s->na, s->nz, s->nz == 1 ? "" : "s");
        else
            snprintf(t, room, "The carry out of the top column, %" PRIu64 ", becomes z[%"
                     PRId64 "]: z has %" PRId64 " digits.", (uint64_t)s->carry, s->na, s->nz);
        begin_frame(tr, text);
        row(tr->out, true, (Row){ "a", "", s->a, s->na, -1, NULL, s->na + 1 });
        row(tr->out, false, (Row){ "b", "", s->b, s->nb, -1, NULL, s->na + 1 });
        snprintf(sub, sizeof sub, "size %" PRId64, s->nz);
        row(tr->out, false, (Row){ "z", sub, s->z, s->nz, -1, NULL, s->na + 1 });
        end_frame(tr, NULL, false);
        return;
    case INT_DEC_DIGIT:
        if (s->i == s->na - 1)
            snprintf(t, room, "print() asks for the int's repr, and int_to_decimal() builds it "
                     "in base 10**9, from the top digit down: out starts as the top digit, "
                     "%" PRIu32 ", split into base 10**9 digits.", s->a[s->i]);
        else
            snprintf(t, room, "Digit %" PRId64 ", %" PRIu32 ": out = out * 2**30 + %" PRIu32
                     ", one base 10**9 digit at a time from the bottom, each keeping the "
                     "remainder by 10**9 and carrying the quotient up. out has %" PRId64
                     " digit%s.", s->i, s->a[s->i], s->a[s->i], s->nz, s->nz == 1 ? "" : "s");
        begin_frame(tr, text);
        snprintf(sub, sizeof sub, "base 2**30");
        row(tr->out, true, (Row){ "int", sub, s->a, s->na, s->i, "on", 0 });
        row(tr->out, false, (Row){ "out", "base 10**9", s->z, s->nz, -2, "new", 0 });
        end_frame(tr, NULL, false);
        return;
    case INT_DEC_END:
        snprintf(t, room, "Each base 10**9 digit becomes nine decimal digits, padded with "
                 "zeros on the left except the top one: \"%.*s\".", s->text_len, s->text);
        begin_frame(tr, text);
        row(tr->out, true, (Row){ "int", "base 2**30", s->a, s->na, -1, NULL, 0 });
        row(tr->out, false, (Row){ "out", "base 10**9", s->z, s->nz, -1, NULL, 0 });
        end_frame(tr, s->text, true);
        return;
    }
}

void itrace_begin(ITrace *tr, FILE *out, const char *src)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    tracing = tr;
    int_hook = on_int;
    fputs("{\"frames\": [\n", out);
}

void itrace_eval_step(void *ctx, const Eval *ev, const EStep *s)
{
    ITrace *tr = ctx;
    (void)ev;
    if (s->kind == ESTEP_CALL && s->stmt)
        tr->stmt = s->stmt;
}

void itrace_end(ITrace *tr, const Eval *ev)
{
    (void)ev;
    fputs("\n]}\n", tr->out);
    int_hook = NULL;
    tracing = NULL;
}

#include <stdlib.h>
#include <string.h>

#include "opcode.h"
#include "trace.h"
#include "vtrace.h"

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

static void json_pos(FILE *out, Pos p)
{
    fprintf(out, "[%d, %d, %d, %d]", p.lineno, p.col_offset, p.end_lineno, p.end_col_offset);
}

static void json_repr(FILE *out, Object *o)
{
    char *text = o ? object_repr_alloc(o) : NULL;
    json_cstr(out, !o ? "NULL" : text ? text : "?");
    free(text);
}

/* {"source": ..., "code": [{"at", "op", "arg", "text", "pos"}...],
    "steps": [{"at", "stack": [...], "vars": [[name, value]...]}...],
    "error": ...}. One step before each instruction, so the last one shows
   the stack RETURN_VALUE finds. */
void vtrace_begin(VTrace *t, FILE *out, const char *src, const Code *c)
{
    *t = (VTrace){ out, c, 0 };
    fprintf(out, "{\"source\": ");
    json_cstr(out, src);
    fprintf(out, ", \"stacksize\": %d, \"code\": [", c->stacksize);
    for (int i = 0, op, arg; i < c->nunits;) {
        char text[80];
        int at = i;
        i = code_decode(c, i, &op, &arg);
        code_describe_arg(c, i, op, arg, text, sizeof text);
        fprintf(out, "%s\n  {\"at\": %d, \"op\": ", at ? "," : "", 2 * at);
        json_cstr(out, opcode_name(op));
        if (opcode_arg(op) != ARG_NONE)
            fprintf(out, ", \"arg\": %d", arg);
        fprintf(out, ", \"text\": ");
        json_cstr(out, text);
        fprintf(out, ", \"pos\": ");
        json_pos(out, c->positions[at]);
        fputc('}', out);
    }
    fprintf(out, "],\n \"steps\": [");
}

void vtrace_step(void *ctx, const Eval *ev, const Code *c, int unit, Object *const *stack,
                 int depth)
{
    VTrace *t = ctx;
    (void)c;
    fprintf(t->out, "%s\n  {\"at\": %d, \"stack\": [", t->steps++ ? "," : "", 2 * unit);
    for (int i = 0; i < depth; i++) {
        if (i)
            fprintf(t->out, ", ");
        json_repr(t->out, stack[i]);
    }
    fprintf(t->out, "], \"vars\": [");
    int64_t pos = 0;
    Object *key, *value;
    for (int n = 0; dict_next(ev->globals, &pos, &key, &value); n++) {
        int64_t len;
        char *name = str_as_utf8(key, &len, false);
        fprintf(t->out, "%s[", n ? ", " : "");
        json_cstr(t->out, name);
        fprintf(t->out, ", ");
        json_repr(t->out, value);
        fputc(']', t->out);
        free(name);
    }
    fprintf(t->out, "]}");
}

void vtrace_end(VTrace *t, const Eval *ev)
{
    fprintf(t->out, "],\n \"error\": ");
    if (ev->error)
        json_cstr(t->out, ev->error);
    else
        fprintf(t->out, "null");
    fprintf(t->out, "}\n");
}

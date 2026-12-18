#include <string.h>

#include "comptrace.h"
#include "opcode.h"
#include "trace.h"

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

static void json_pos(FILE *out, Pos p)
{
    fprintf(out, "[%d, %d, %d, %d]", p.lineno, p.col_offset, p.end_lineno, p.end_col_offset);
}

/* {"source": ..., "steps": [{"node", "pos", "label" or "op", "arg", ...}]}.
   One step for each instruction written and each label placed. A jump's
   argument is its label's number. */
void compile_trace_begin(CompileTrace *t, FILE *out, const char *src)
{
    *t = (CompileTrace){ out, 0 };
    fprintf(out, "{\"source\": ");
    json_cstr(out, src);
    fprintf(out, ", \"steps\": [");
}

void compile_trace_step(void *ctx, const Code *c, const CompileStep *s)
{
    CompileTrace *t = ctx;
    fprintf(t->out, "%s\n  {\"node\": ", t->steps++ ? "," : "");
    json_cstr(t->out, s->expr ? expr_kind_name(s->expr->kind)
                      : s->stmt ? stmt_kind_name(s->stmt->kind) : "Module");
    fprintf(t->out, ", \"pos\": ");
    json_pos(t->out, s->expr ? s->expr->pos : s->stmt ? s->stmt->pos : NO_LOCATION);
    if (s->label >= 0) {
        fprintf(t->out, ", \"label\": %d, \"marks\": %d}", s->label, s->seq->labels[s->label]);
        return;
    }
    const Instr *ins = &s->seq->items[s->seq->n - 1];
    char text[80];
    fprintf(t->out, ", \"op\": ");
    json_cstr(t->out, opcode_name(ins->op));
    if (opcode_arg(ins->op) == ARG_JUMP) {
        fprintf(t->out, ", \"to\": %d}", ins->arg);
        return;
    }
    code_describe_arg(c, 0, ins->op, ins->arg, text, sizeof text);
    if (opcode_arg(ins->op) != ARG_NONE)
        fprintf(t->out, ", \"arg\": %d", ins->arg);
    fprintf(t->out, ", \"text\": ");
    json_cstr(t->out, text);
    fputc('}', t->out);
}

void compile_trace_end(CompileTrace *t)
{
    fprintf(t->out, "]}\n");
}

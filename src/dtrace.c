/* --decisions and --trace-decide: see dtrace.h. */
#include <stdlib.h>
#include <string.h>

#include "dtrace.h"
#include "trace.h"

void dtrace_begin(DTrace *tr, FILE *out, bool json, const char *src, int len,
                  bool implicit_newline)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->json = json;
    Tokenizer t;
    tokenizer_init(&t, src, len, implicit_newline);
    int cap = 0;
    for (;;) {
        Token tok = next_token(&t);
        if (tok.type == TOK_ERRORTOKEN)
            break;
        if (tr->ntokens == cap) {
            cap = cap ? 2 * cap : 64;
            tr->tokens = realloc(tr->tokens, sizeof *tr->tokens * (size_t)cap);
            if (!tr->tokens) {
                perror("minipy");
                exit(2);
            }
        }
        tr->tokens[tr->ntokens++] = tok;
        if (tok.type == TOK_ENDMARKER)
            break;
    }
    if (json)
        fputs("{\"frames\": [\n", out);
    else
        fprintf(out, "%-6s %-12s %-16s %s\n", "token", "function", "looked at", "chose");
}

/* Token i as text: its spelling, or its type for those without one. */
static void label(char *buf, size_t size, const DTrace *tr, int i)
{
    if (i < 0 || i >= tr->ntokens) {
        snprintf(buf, size, "?");
        return;
    }
    const Token *t = &tr->tokens[i];
    if (t->type == TOK_NEWLINE || t->type == TOK_INDENT || t->type == TOK_DEDENT ||
        t->type == TOK_ENDMARKER)
        snprintf(buf, size, "%s", token_name(t->type));
    else
        snprintf(buf, size, "%.*s", t->len > 20 ? 20 : t->len, t->start);
}

static void looked_at(char *buf, size_t size, const DTrace *tr, const Decision *d)
{
    char a[32], b[32];
    label(a, sizeof a, tr, d->token);
    if (d->peeked) {
        label(b, sizeof b, tr, d->token + 1);
        snprintf(buf, size, "%s, then %s", a, b);
    } else {
        snprintf(buf, size, "%s", a);
    }
}

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

/* One frame: the caption, the tokens, the table of choices so far. */
static void frame(DTrace *tr, const char *caption, const Decision *now)
{
    FILE *out = tr->out;
    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, caption);
    fputs(", \"blocks\": [\n  {\"label\": \"tokens\", \"row\": [", out);
    for (int i = 0; i < tr->ntokens; i++) {
        char text[32];
        label(text, sizeof text, tr, i);
        fputs(i ? ", " : "", out);
        fputs("{\"t\": ", out);
        json_cstr(out, text);
        if (now && i == now->token)
            fputs(", \"c\": \"on\"", out);
        else if (now && now->peeked && i == now->token + 1)
            fputs(", \"c\": \"new\"", out);
        fputc('}', out);
    }
    fputs("]},\n  {\"label\": \"choices so far\", \"table\": {\"cols\": "
          "[\"function\", \"looked at\", \"chose\"], \"rows\": [", out);
    for (int i = 0; i < tr->ndecisions; i++) {
        const Decision *d = &tr->decisions[i];
        char seen[80];
        looked_at(seen, sizeof seen, tr, d);
        fputs(i ? ",\n    {\"v\": [" : "\n    {\"v\": [", out);
        json_cstr(out, d->rule);
        fputs(", ", out);
        json_cstr(out, seen);
        fputs(", ", out);
        json_cstr(out, d->choice);
        fprintf(out, "]%s}", d == now ? ", \"c\": \"new\"" : "");
    }
    fputs("]}}\n]}", out);
}

void dtrace_step(void *ctx, const Parser *p, const PStep *s)
{
    DTrace *tr = ctx;
    if (s->kind != PSTEP_DECIDE)
        return;
    Decision d = { p->tokens_read - 1 - (p->has_ahead ? 1 : 0), s->peeked, s->rule, s->choice };
    tr->choices++;
    tr->peeks += d.peeked;
    char seen[80];
    looked_at(seen, sizeof seen, tr, &d);
    if (!tr->json) {
        fprintf(tr->out, "%5d  %-12s %-16s %s\n", d.token, d.rule, seen, d.choice);
        return;
    }
    if (tr->ndecisions == DTRACE_MAX)
        return;
    tr->decisions[tr->ndecisions] = d;
    const Decision *now = &tr->decisions[tr->ndecisions++];
    char caption[300];
    snprintf(caption, sizeof caption, "%s(), at token %d: having looked at %s, it parses %s.",
             d.rule, d.token, seen, d.choice);
    frame(tr, caption, now);
}

void dtrace_end(DTrace *tr, const Parser *p)
{
    char summary[300];
    snprintf(summary, sizeof summary, "%s%d tokens, each read once; %d choices, %d of them "
             "after looking one token further.", p->error ? "Stopped with an error. " : "",
             p->tokens_read, tr->choices, tr->peeks);
    if (tr->json) {
        frame(tr, summary, NULL);
        fputs("\n]}\n", tr->out);
    } else {
        fprintf(tr->out, "%s\n", summary);
    }
    free(tr->tokens);
}

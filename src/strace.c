/* --trace-stmt: see strace.h. This file only draws; the parser calls
 * strace_step() through its hook and does not know what is drawn.
 */
#include <stdlib.h>
#include <string.h>

#include "strace.h"
#include "trace.h"

void strace_begin(STrace *tr, FILE *out, const char *src, int len, bool implicit_newline)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;

    /* Read every token now, with a tokenizer of our own, so each frame can
       show the whole input. The parser's tokenizer reads the same ones. */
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
        if (tok.line > tr->nlines)
            tr->nlines = tok.line;
        if (tok.type == TOK_ENDMARKER)
            break;
    }
    fputs("{\"callsLabel\": \"statement functions running, outermost first\",\n"
          " \"treesLabel\": \"statements built, not yet in a block\",\n"
          " \"frames\": [\n", out);
}

void strace_end(STrace *tr)
{
    fputs("\n]}\n", tr->out);
    free(tr->tokens);
}

/* Line `line` of the source, from column col to its end. */
static const char *line_text(const STrace *tr, int line, int col, int *len)
{
    const char *s = tr->src;
    for (int i = 1; i < line && *s; s++)
        if (*s == '\n')
            i++;
    const char *e = strchr(s, '\n');
    if (!e)
        e = s + strlen(s);
    *len = (int)(e - s) - col;
    return s + col;
}

/* The source text of a node, if it is on one line, else its kind. */
static void pos_text(const STrace *tr, char *buf, size_t size, Pos pos, const char *kind)
{
    if (pos.lineno != pos.end_lineno) {
        snprintf(buf, size, "%s", kind);
        return;
    }
    int len;
    const char *s = line_text(tr, pos.lineno, pos.col_offset, &len);
    len = pos.end_col_offset - pos.col_offset;
    if (len > 32)
        snprintf(buf, size, "%.29s...", s);
    else
        snprintf(buf, size, "%.*s", len, s);
}

/* ------------------------------------------------------------- nodes */

static void sep(FILE *out, bool *first)
{
    fputs(*first ? "" : ", ", out);
    *first = false;
}

static void leaf(const STrace *tr, bool *first, const char *edge, const Expr *e)
{
    if (!e)
        return;
    char text[64];
    pos_text(tr, text, sizeof text, e->pos, expr_kind_name(e->kind));
    sep(tr->out, first);
    fputs("{\"t\": ", tr->out);
    json_str(tr->out, expr_kind_name(e->kind), (int)strlen(expr_kind_name(e->kind)));
    fputs(", \"s\": ", tr->out);
    json_str(tr->out, text, (int)strlen(text));
    fprintf(tr->out, ", \"e\": \"%s\"}", edge);
}

static void write_stmt(const STrace *tr, const Stmt *s, const char *edge, const char *mark);

static void stmts(const STrace *tr, bool *first, const char *edge, StmtList l)
{
    for (int i = 0; i < l.n; i++) {
        sep(tr->out, first);
        write_stmt(tr, l.items[i], edge, NULL);
    }
}

/* {"t": kind, "s": detail, "e": the parent's field, "c": mark, "k": [...]} */
static void write_stmt(const STrace *tr, const Stmt *s, const char *edge, const char *mark)
{
    FILE *out = tr->out;
    const char *kind = stmt_kind_name(s->kind);
    fputs("{\"t\": ", out);
    json_str(out, kind, (int)strlen(kind));
    if (s->kind == FunctionDef_kind) {
        fputs(", \"s\": ", out);
        json_str(out, s->v.FunctionDef.name, (int)strlen(s->v.FunctionDef.name));
    } else if (s->kind == AugAssign_kind) {
        fprintf(out, ", \"s\": \"%s\"", operator_name(s->v.AugAssign.op));
    }
    if (edge)
        fprintf(out, ", \"e\": \"%s\"", edge);
    if (mark)
        fprintf(out, ", \"c\": \"%s\"", mark);
    fputs(", \"k\": [", out);
    bool first = true;
    switch (s->kind) {
    case FunctionDef_kind: {
        const Arguments *a = s->v.FunctionDef.args;
        char params[128] = "";
        for (int i = 0; i < a->args.n; i++) {
            size_t n = strlen(params);
            snprintf(params + n, sizeof params - n, "%s%s", i ? ", " : "", a->args.items[i]->arg);
        }
        sep(out, &first);
        fputs("{\"t\": \"arguments\", \"s\": ", out);
        json_str(out, params, (int)strlen(params));
        fputs(", \"e\": \"args\"}", out);
        stmts(tr, &first, "body", s->v.FunctionDef.body);
        break;
    }
    case Return_kind: leaf(tr, &first, "value", s->v.Return.value); break;
    case Assign_kind:
        for (int i = 0; i < s->v.Assign.targets.n; i++)
            leaf(tr, &first, "targets", s->v.Assign.targets.items[i]);
        leaf(tr, &first, "value", s->v.Assign.value);
        break;
    case AugAssign_kind:
        leaf(tr, &first, "target", s->v.AugAssign.target);
        leaf(tr, &first, "value", s->v.AugAssign.value);
        break;
    case While_kind:
        leaf(tr, &first, "test", s->v.While.test);
        stmts(tr, &first, "body", s->v.While.body);
        stmts(tr, &first, "orelse", s->v.While.orelse);
        break;
    case If_kind:
        leaf(tr, &first, "test", s->v.If.test);
        stmts(tr, &first, "body", s->v.If.body);
        stmts(tr, &first, "orelse", s->v.If.orelse);
        break;
    case Delete_kind:
        for (int i = 0; i < s->v.Delete.targets.n; i++)
            leaf(tr, &first, "targets", s->v.Delete.targets.items[i]);
        break;
    case Expr_kind: leaf(tr, &first, "value", s->v.Expr.value); break;
    case Pass_kind: case Break_kind: case Continue_kind: case Import_kind: break;
    }
    fputs("]}", out);
}

/* Whether x is s or inside one of its blocks. */
static bool within(const Stmt *s, const Stmt *x)
{
    if (s == x)
        return true;
    StmtList lists[2] = { { 0, NULL }, { 0, NULL } };
    if (s->kind == FunctionDef_kind)
        lists[0] = s->v.FunctionDef.body;
    else if (s->kind == While_kind)
        lists[0] = s->v.While.body, lists[1] = s->v.While.orelse;
    else if (s->kind == If_kind)
        lists[0] = s->v.If.body, lists[1] = s->v.If.orelse;
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < lists[j].n; i++)
            if (within(lists[j].items[i], x))
                return true;
    return false;
}

static void forest_add(STrace *tr, const Stmt *s)
{
    int n = 0;
    for (int i = 0; i < tr->nforest; i++)
        if (!within(s, tr->forest[i]))
            tr->forest[n++] = tr->forest[i];
    tr->nforest = n;
    if (tr->nforest < STRACE_MAX)
        tr->forest[tr->nforest++] = s;
}

static int block_size(const Stmt *s)
{
    switch (s->kind) {
    case FunctionDef_kind: return s->v.FunctionDef.body.n;
    case While_kind: return s->v.While.body.n;
    case If_kind: return s->v.If.body.n;
    default: return 0;
    }
}

/* ------------------------------------------------------------- frames */

static const char *top(const STrace *tr)
{
    return tr->ncalls ? tr->calls[tr->ncalls - 1] : "";
}

/* Returns false for a step that gets no frame of its own. */
static bool caption(char *buf, size_t size, STrace *tr, const Parser *p, const PStep *s)
{
    char text[64];
    int cur = p->tokens_read - 1 - (p->has_ahead ? 1 : 0);
    switch (s->kind) {
    case PSTEP_RULE:
        if (strcmp(s->rule, "file") == 0)
            snprintf(buf, size, "file() parses statements until ENDMARKER. Each line "
                     "starts with a keyword or an expression, and that decides what follows.");
        else if (strcmp(s->rule, "function_def") == 0)
            snprintf(buf, size, "'def' starts a function definition: function_def() reads "
                     "the name, the parameters and the ':', then calls block().");
        else if (strcmp(s->rule, "while_stmt") == 0)
            snprintf(buf, size, "'while' starts a loop: while_stmt() parses the condition and "
                     "the ':', then calls block().");
        else if (strcmp(s->rule, "if_stmt") == 0 || strcmp(s->rule, "elif_stmt") == 0)
            snprintf(buf, size, "'%s' starts an if statement: %s() parses the condition and "
                     "the ':', then calls block().", s->rule[0] == 'i' ? "if" : "elif", s->rule);
        else
            return false;
        return true;
    case PSTEP_RULE_END:
        if (strcmp(s->rule, "file") != 0)
            return false;
        snprintf(buf, size, "ENDMARKER: file() returns a Module with %d statement%s.",
                 tr->nforest, tr->nforest == 1 ? "" : "s");
        return true;
    case PSTEP_LAYOUT:
        if (s->token.type == TOK_NEWLINE && strcmp(top(tr), "block") != 0)
            return false;       /* the end of a simple statement's line */
        if (s->token.type == TOK_NEWLINE)
            snprintf(buf, size, "The ':' ends the line, so the body is on the lines below: "
                     "block() takes the NEWLINE, and an INDENT must come next.");
        else if (s->token.type == TOK_INDENT)
            snprintf(buf, size, "INDENT: this line is indented deeper than the one before. "
                     "The block begins here, where C would have '{'. block() calls "
                     "statement() until a DEDENT.");
        else if (cur > 0 && tr->tokens[cur - 1].type == TOK_DEDENT)
            snprintf(buf, size, "Another DEDENT before the same line: it went back more than "
                     "one level, so the enclosing block ends too.");
        else
            snprintf(buf, size, "DEDENT: the indentation goes back one level. The block ends "
                     "here, where C would have '}'. block() returns its statements.");
        return true;
    case PSTEP_STMT:
        pos_text(tr, text, sizeof text, s->stmt->pos, stmt_kind_name(s->stmt->kind));
        if (s->stmt->kind == FunctionDef_kind || s->stmt->kind == While_kind ||
            s->stmt->kind == If_kind) {
            int n = block_size(s->stmt);
            snprintf(buf, size, "%s() has its block: it builds %s, with %d statement%s in "
                     "its body.", top(tr), stmt_kind_name(s->stmt->kind), n, n == 1 ? "" : "s");
        } else {
            snprintf(buf, size, "simple_stmts() parses %s and builds %s. The NEWLINE after "
                     "it ends the line.", text, stmt_kind_name(s->stmt->kind));
        }
        return true;
    case PSTEP_ERROR:
        snprintf(buf, size, "Stop with an error: %s.", p->error);
        return true;
    default:
        return false;
    }
}

static void mark(FILE *out, int i, int cur)
{
    if (i == cur)
        fputs(", \"c\": \"on\"", out);
    else if (i < cur)
        fputs(", \"c\": \"done\"", out);
}

static void layout_token(FILE *out, bool *first, const Token *t, int i, int cur)
{
    sep(out, first);
    fprintf(out, "{\"t\": \"%s\"", token_name(t->type));
    mark(out, i, cur);
    fputc('}', out);
}

/* One row per source line: its INDENT or DEDENT tokens, its code, and the
   NEWLINE that ends it. The last row holds the DEDENTs and ENDMARKER that
   end the input. */
static void write_lines(const STrace *tr, int cur)
{
    FILE *out = tr->out;
    for (int line = 1; line <= tr->nlines; line++) {
        int first_code = -1, last_code = -1;
        bool first = true;
        fputs(line > 1 ? ",\n   {\"pre\": [" : "\n   {\"pre\": [", out);
        for (int i = 0; i < tr->ntokens; i++) {
            const Token *t = &tr->tokens[i];
            if (t->line != line)
                continue;
            if (t->type == TOK_INDENT || t->type == TOK_DEDENT)
                layout_token(out, &first, t, i, cur);
            else if (t->type != TOK_NEWLINE && t->type != TOK_ENDMARKER) {
                if (first_code < 0)
                    first_code = i;
                last_code = i;
            }
        }
        fputs("]", out);
        if (first_code >= 0) {
            const Token *a = &tr->tokens[first_code], *b = &tr->tokens[last_code];
            int len;
            const char *s = line_text(tr, line, a->col, &len);
            if (b->end_line == line)
                len = b->end_col - a->col;
            fprintf(out, ", \"indent\": %d, \"code\": {\"t\": ", a->col);
            json_str(out, s, len);
            if (first_code <= cur && cur <= last_code)
                fputs(", \"c\": \"on\"", out);
            else if (last_code < cur)
                fputs(", \"c\": \"done\"", out);
            fputc('}', out);
        }
        fputs(", \"post\": [", out);
        first = true;
        for (int i = 0; i < tr->ntokens; i++) {
            const Token *t = &tr->tokens[i];
            if (t->line == line && (t->type == TOK_NEWLINE || t->type == TOK_ENDMARKER))
                layout_token(out, &first, t, i, cur);
        }
        fputs("]}", out);
    }
}

void strace_step(void *ctx, const Parser *p, const PStep *s)
{
    STrace *tr = ctx;
    FILE *out = tr->out;
    char cap[512];

    if (s->kind == PSTEP_STMT)
        forest_add(tr, s->stmt);
    bool shown = caption(cap, sizeof cap, tr, p, s);
    if (s->kind == PSTEP_RULE && tr->ncalls < STRACE_MAX)
        tr->calls[tr->ncalls++] = s->rule;
    if (!shown) {
        if (s->kind == PSTEP_RULE_END && tr->ncalls > 0)
            tr->ncalls--;
        return;
    }

    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_str(out, cap, (int)strlen(cap));

    int cur = p->tokens_read - 1 - (p->has_ahead ? 1 : 0);
    fputs(",\n \"lines\": [", out);
    write_lines(tr, cur);

    fputs("],\n \"calls\": [", out);
    for (int i = 0; i < tr->ncalls; i++) {
        fputs(i ? ", " : "", out);
        fputs("{\"t\": ", out);
        char name[40];
        snprintf(name, sizeof name, "%s()", tr->calls[i]);
        json_str(out, name, (int)strlen(name));
        fprintf(out, "%s}", i == tr->ncalls - 1 ? ", \"c\": \"on\"" : "");
    }

    fputs("],\n \"trees\": [", out);
    for (int i = 0; i < tr->nforest; i++) {
        bool fresh = i == tr->nforest - 1 && s->kind == PSTEP_STMT;
        fputs(i ? ", " : "", out);
        write_stmt(tr, tr->forest[i], NULL, fresh ? "new" : NULL);
    }
    fputs("]}", out);
    if (s->kind == PSTEP_RULE_END && tr->ncalls > 0)
        tr->ncalls--;
}

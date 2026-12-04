/* --trace-expr: see ptrace.h. This file only draws; the parser calls
 * ptrace_step() through its hook and does not know what is drawn.
 */
#include <stdlib.h>
#include <string.h>

#include "literal.h"
#include "ptrace.h"
#include "trace.h"

static const char *source;      /* for the text of a node, by its position */
static const char **line_starts;
static int nlines;

void ptrace_begin(PTrace *tr, FILE *out, const char *src, int len, bool implicit_newline)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;

    /* Read every token now, with a tokenizer of our own, so each frame can
       show the whole input. The parser's tokenizer reads the same ones. */
    Tokenizer t;
    tokenizer_init(&t, src, len, implicit_newline);
    int cap = 0;
    for (;;) {
        Token tok = next_token(&t);
        if (tok.type == TOK_ERRORTOKEN || tok.type == TOK_ENDMARKER)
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
    }

    source = src;
    nlines = 0;
    line_starts = malloc(sizeof *line_starts * (size_t)(len + 2));
    if (!line_starts) {
        perror("minipy");
        exit(2);
    }
    line_starts[nlines++] = src;
    for (int i = 0; i < len; i++)
        if (src[i] == '\n')
            line_starts[nlines++] = src + i + 1;
    fputs("{\"frames\": [\n", out);
}

void ptrace_end(PTrace *tr)
{
    fputs("\n]}\n", tr->out);
    free(tr->tokens);
    free(line_starts);
}

/* The source text a node spans, if it is on one line. */
static void node_text(char *buf, size_t size, const Expr *e)
{
    if (e->pos.lineno != e->pos.end_lineno || e->pos.lineno > nlines) {
        snprintf(buf, size, "%s", expr_kind_name(e->kind));
        return;
    }
    const char *s = line_starts[e->pos.lineno - 1] + e->pos.col_offset;
    snprintf(buf, size, "%.*s", e->pos.end_col_offset - e->pos.col_offset, s);
}

/* ------------------------------------------------------------- nodes */

static void write_node(FILE *out, const Expr *e, const char *edge, const char *mark);

static void kids(FILE *out, bool *first, const char *edge, const Expr *e)
{
    if (!e)
        return;
    fputs(*first ? "" : ", ", out);
    *first = false;
    write_node(out, e, edge, NULL);
}

static void kid_list(FILE *out, bool *first, const char *edge, ExprList l)
{
    for (int i = 0; i < l.n; i++)
        kids(out, first, edge, l.items[i]);
}

/* {"t": kind, "s": detail, "e": the parent's field, "c": mark, "k": [...]} */
static void write_node(FILE *out, const Expr *e, const char *edge, const char *mark)
{
    char detail[128] = "";
    switch (e->kind) {
    case BoolOp_kind:
        snprintf(detail, sizeof detail, "%s", e->v.BoolOp.op == And ? "And" : "Or");
        break;
    case BinOp_kind:
        snprintf(detail, sizeof detail, "%s", operator_name(e->v.BinOp.op));
        break;
    case UnaryOp_kind:
        snprintf(detail, sizeof detail, "%s", unary_operator_name(e->v.UnaryOp.op));
        break;
    case Compare_kind:
        for (int i = 0; i < e->v.Compare.ops.n; i++) {
            size_t n = strlen(detail);
            snprintf(detail + n, sizeof detail - n, "%s%s", i ? " " : "",
                     cmp_operator_name(e->v.Compare.ops.items[i]));
        }
        break;
    case Constant_kind:
    case Name_kind:
        node_text(detail, sizeof detail, e);
        break;
    case Attribute_kind:
        snprintf(detail, sizeof detail, ".%s", e->v.Attribute.attr);
        break;
    default:
        break;
    }
    fputs("{\"t\": ", out);
    json_str(out, expr_kind_name(e->kind), (int)strlen(expr_kind_name(e->kind)));
    if (detail[0]) {
        fputs(", \"s\": ", out);
        json_str(out, detail, (int)strlen(detail));
    }
    if (edge)
        fprintf(out, ", \"e\": \"%s\"", edge);
    if (mark)
        fprintf(out, ", \"c\": \"%s\"", mark);
    fputs(", \"k\": [", out);
    bool first = true;
    switch (e->kind) {
    case BoolOp_kind: kid_list(out, &first, "values", e->v.BoolOp.values); break;
    case BinOp_kind:
        kids(out, &first, "left", e->v.BinOp.left);
        kids(out, &first, "right", e->v.BinOp.right);
        break;
    case UnaryOp_kind: kids(out, &first, "operand", e->v.UnaryOp.operand); break;
    case IfExp_kind:
        kids(out, &first, "test", e->v.IfExp.test);
        kids(out, &first, "body", e->v.IfExp.body);
        kids(out, &first, "orelse", e->v.IfExp.orelse);
        break;
    case Dict_kind:
        for (int i = 0; i < e->v.Dict.keys.n; i++) {
            kids(out, &first, "keys", e->v.Dict.keys.items[i]);
            kids(out, &first, "values", e->v.Dict.values.items[i]);
        }
        break;
    case Set_kind: kid_list(out, &first, "elts", e->v.Set.elts); break;
    case List_kind: kid_list(out, &first, "elts", e->v.List.elts); break;
    case Tuple_kind: kid_list(out, &first, "elts", e->v.Tuple.elts); break;
    case Compare_kind:
        kids(out, &first, "left", e->v.Compare.left);
        kid_list(out, &first, "comparators", e->v.Compare.comparators);
        break;
    case Call_kind:
        kids(out, &first, "func", e->v.Call.func);
        kid_list(out, &first, "args", e->v.Call.args);
        for (int i = 0; i < e->v.Call.keywords.n; i++)
            kids(out, &first, e->v.Call.keywords.items[i]->arg, e->v.Call.keywords.items[i]->value);
        break;
    case Attribute_kind: kids(out, &first, "value", e->v.Attribute.value); break;
    case Subscript_kind:
        kids(out, &first, "value", e->v.Subscript.value);
        kids(out, &first, "slice", e->v.Subscript.slice);
        break;
    case Slice_kind:
        kids(out, &first, "lower", e->v.Slice.lower);
        kids(out, &first, "upper", e->v.Slice.upper);
        kids(out, &first, "step", e->v.Slice.step);
        break;
    case Constant_kind: case Name_kind:
        break;
    }
    fputs("]}", out);
}

/* -------------------------------------------------------------- forest */

/* Whether x is e or one of its parts, at any depth. */
static bool within(const Expr *e, const Expr *x)
{
    if (!e)
        return false;
    if (e == x)
        return true;
    switch (e->kind) {
    case BoolOp_kind:
        for (int i = 0; i < e->v.BoolOp.values.n; i++)
            if (within(e->v.BoolOp.values.items[i], x))
                return true;
        return false;
    case BinOp_kind: return within(e->v.BinOp.left, x) || within(e->v.BinOp.right, x);
    case UnaryOp_kind: return within(e->v.UnaryOp.operand, x);
    case IfExp_kind:
        return within(e->v.IfExp.test, x) || within(e->v.IfExp.body, x) ||
               within(e->v.IfExp.orelse, x);
    case Compare_kind:
        for (int i = 0; i < e->v.Compare.comparators.n; i++)
            if (within(e->v.Compare.comparators.items[i], x))
                return true;
        return within(e->v.Compare.left, x);
    case Call_kind:
        for (int i = 0; i < e->v.Call.args.n; i++)
            if (within(e->v.Call.args.items[i], x))
                return true;
        for (int i = 0; i < e->v.Call.keywords.n; i++)
            if (within(e->v.Call.keywords.items[i]->value, x))
                return true;
        return within(e->v.Call.func, x);
    case Attribute_kind: return within(e->v.Attribute.value, x);
    case Subscript_kind: return within(e->v.Subscript.value, x) || within(e->v.Subscript.slice, x);
    case Slice_kind:
        return within(e->v.Slice.lower, x) || within(e->v.Slice.upper, x) ||
               within(e->v.Slice.step, x);
    case Dict_kind:
        for (int i = 0; i < e->v.Dict.keys.n; i++)
            if (within(e->v.Dict.keys.items[i], x) || within(e->v.Dict.values.items[i], x))
                return true;
        return false;
    case Set_kind: case List_kind: case Tuple_kind: {
        ExprList l = e->kind == Set_kind ? e->v.Set.elts
                   : e->kind == List_kind ? e->v.List.elts : e->v.Tuple.elts;
        for (int i = 0; i < l.n; i++)
            if (within(l.items[i], x))
                return true;
        return false;
    }
    case Constant_kind: case Name_kind:
        return false;
    }
    return false;
}

/* A node was built: the trees it took as parts leave the forest (also
   those built inside a call's parentheses, say), and it joins it. */
static void forest_add(PTrace *tr, const Expr *e)
{
    int n = 0;
    for (int i = 0; i < tr->nforest; i++)
        if (!within(e, tr->forest[i]))
            tr->forest[n++] = tr->forest[i];
    tr->nforest = n;
    if (tr->nforest < PTRACE_MAX)
        tr->forest[tr->nforest++] = e;
}

/* ------------------------------------------------------------- frames */

static void token_label(char *buf, size_t size, const Token *t)
{
    if (t->type == TOK_NEWLINE || t->type == TOK_INDENT || t->type == TOK_DEDENT ||
        t->type == TOK_ENDMARKER)
        snprintf(buf, size, "%s", token_name(t->type));
    else
        snprintf(buf, size, "%.*s", t->len > 40 ? 40 : t->len, t->start);
}

static void caption(char *buf, size_t size, PTrace *tr, const Parser *p, const PStep *s)
{
    char text[256], tok[64];
    token_label(tok, sizeof tok, &p->tok);
    int min = s->min_prec;
    switch (s->kind) {
    case PSTEP_ENTER:
        if (tr->ncalls == 0)
            snprintf(buf, size, "comparison() calls binary(%d): parse an operand, then take "
                     "every operator of precedence %d or more.", min, min);
        else
            snprintf(buf, size, "binary(%d): parse an operand, then take only operators of "
                     "precedence %d or more.", min, min);
        break;
    case PSTEP_OPERAND:
        node_text(text, sizeof text, s->node);
        snprintf(buf, size, "The operand: %s %s, from primary().",
                 expr_kind_name(s->node->kind), text);
        break;
    case PSTEP_LOOK:
        node_text(text, sizeof text, tr->forest[tr->nforest - 1]);
        if (s->prec == 0)
            snprintf(buf, size, "%s is not a binary operator: binary(%d) returns %s.",
                     tok, min, text);
        else if (s->prec < min)
            snprintf(buf, size, "'%s' has precedence %d, less than %d: binary(%d) returns %s "
                     "and leaves '%s' to its caller.", tok, s->prec, min, min, text, tok);
        else if (s->prec == PREC_POWER)
            snprintf(buf, size, "'%s' has precedence %d, at least %d: take it. ** groups to "
                     "the right, so its right side is binary(%d), where another ** can join.",
                     tok, s->prec, min, s->prec);
        else
            snprintf(buf, size, "'%s' has precedence %d, at least %d: take it. Its right side "
                     "is binary(%d), which takes only operators that bind tighter.",
                     tok, s->prec, min, s->prec + 1);
        break;
    case PSTEP_BUILD:
        node_text(text, sizeof text, s->node);
        snprintf(buf, size, "Build %s(%s) from the two sides: %s.", expr_kind_name(s->node->kind),
                 s->node->kind == BinOp_kind ? operator_name(s->node->v.BinOp.op)
                                             : unary_operator_name(s->node->v.UnaryOp.op),
                 text);
        break;
    case PSTEP_RETURN:
        buf[0] = '\0';
        break;
    case PSTEP_ERROR:
        snprintf(buf, size, "Stop with an error: %s.", p->error);
        break;
    default:
        buf[0] = '\0';
        break;
    }
}

void ptrace_step(void *ctx, const Parser *p, const PStep *s)
{
    PTrace *tr = ctx;
    FILE *out = tr->out;
    char cap[512];

    if (s->kind >= PSTEP_RULE)          /* statements: --trace-stmt's */
        return;
    if (s->kind == PSTEP_RETURN) {      /* shown by the LOOK before it */
        tr->ncalls--;
        return;
    }
    caption(cap, sizeof cap, tr, p, s);
    if (s->kind == PSTEP_ENTER && tr->ncalls < PTRACE_MAX)
        tr->calls[tr->ncalls++] = s->min_prec;
    if (s->kind == PSTEP_OPERAND || s->kind == PSTEP_BUILD)
        forest_add(tr, s->node);

    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_str(out, cap, (int)strlen(cap));

    /* The tokens: consumed ones, then the current one. */
    fputs(",\n \"tokens\": [", out);
    for (int i = 0; i < tr->ntokens; i++) {
        const Token *t = &tr->tokens[i];
        char label[64];
        token_label(label, sizeof label, t);
        fputs(i ? ", " : "", out);
        fputs("{\"t\": ", out);
        json_str(out, label, (int)strlen(label));
        if (t->start == p->tok.start && t->type == p->tok.type)
            fputs(", \"c\": \"on\"", out);
        else if (t->start < p->tok.start)
            fputs(", \"c\": \"done\"", out);
        fputc('}', out);
    }

    /* The running calls of binary(), outermost first. */
    fputs("],\n \"calls\": [", out);
    for (int i = 0; i < tr->ncalls; i++)
        fprintf(out, "%s{\"t\": \"binary(%d)\"%s}", i ? ", " : "", tr->calls[i],
                i == tr->ncalls - 1 ? ", \"c\": \"on\"" : "");

    /* The trees built so far that no node has taken as a part yet. */
    fputs("],\n \"trees\": [", out);
    for (int i = 0; i < tr->nforest; i++) {
        bool fresh = i == tr->nforest - 1 && (s->kind == PSTEP_OPERAND || s->kind == PSTEP_BUILD);
        fputs(i ? ", " : "", out);
        write_node(out, tr->forest[i], NULL, fresh ? "new" : NULL);
    }
    fputs("]}", out);
}

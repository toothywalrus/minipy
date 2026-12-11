/* --trace-eval: see etrace.h. This file only draws; the evaluator calls
 * etrace_step() through its hook and does not know what is drawn.
 */
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "etrace.h"
#include "trace.h"

void etrace_begin(ETrace *tr, FILE *out, const char *src)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    for (const char *s = src; *s; s++)
        tr->nlines += *s == '\n';
    fputs("{\"linesLabel\": \"the program\",\n"
          " \"callsLabel\": \"exec_stmt() and eval() calls running, outermost first\",\n"
          " \"treesLabel\": \"the statement being run, with each value computed so far\",\n"
          " \"frames\": [\n", out);
}

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

static char *copy(const char *s)
{
    char *c = malloc(strlen(s) + 1);
    if (!c) {
        perror("minipy");
        exit(2);
    }
    return strcpy(c, s);
}

/* Line `line` of the source, without its indentation. */
static const char *line_text(const ETrace *tr, int line, int *indent, int *len)
{
    const char *s = tr->src;
    for (int i = 1; i < line && *s; s++)
        if (*s == '\n')
            i++;
    *indent = 0;
    while (s[*indent] == ' ')
        (*indent)++;
    const char *e = strchr(s, '\n');
    *len = (int)((e ? e : s + strlen(s)) - s) - *indent;
    return s + *indent;
}

/* ------------------------------------------------------- known values */

static const Known *known(const ETrace *tr, const Expr *e)
{
    for (int i = 0; i < tr->nknown; i++)
        if (tr->known[i].expr == e)
            return &tr->known[i];
    return NULL;
}

static void forget(ETrace *tr, const Expr *e);

static void forget_list(ETrace *tr, ExprList l)
{
    for (int i = 0; i < l.n; i++)
        forget(tr, l.items[i]);
}

/* Drop the values of e and everything under it: it is about to be
   evaluated again, as a loop's test is. */
static void forget(ETrace *tr, const Expr *e)
{
    for (int i = 0; i < tr->nknown; i++)
        if (tr->known[i].expr == e)
            tr->known[i--] = tr->known[--tr->nknown];
    switch (e->kind) {
    case BoolOp_kind: forget_list(tr, e->v.BoolOp.values); break;
    case BinOp_kind: forget(tr, e->v.BinOp.left); forget(tr, e->v.BinOp.right); break;
    case UnaryOp_kind: forget(tr, e->v.UnaryOp.operand); break;
    case IfExp_kind:
        forget(tr, e->v.IfExp.test);
        forget(tr, e->v.IfExp.body);
        forget(tr, e->v.IfExp.orelse);
        break;
    case Compare_kind:
        forget(tr, e->v.Compare.left);
        forget_list(tr, e->v.Compare.comparators);
        break;
    case Call_kind: forget_list(tr, e->v.Call.args); break;
    default: break;
    }
}

/* Drop the values of a statement's own expressions when the statement runs
   again, as a loop body's statements do: the figure shows a value only once
   eval() has computed it in this run of the statement. Statements nested in
   its body forget theirs when they run. */
static void forget_stmt(ETrace *tr, const Stmt *s)
{
    switch (s->kind) {
    case Return_kind: if (s->v.Return.value) forget(tr, s->v.Return.value); break;
    case Assign_kind:
        forget_list(tr, s->v.Assign.targets);
        forget(tr, s->v.Assign.value);
        break;
    case AugAssign_kind:
        forget(tr, s->v.AugAssign.target);
        forget(tr, s->v.AugAssign.value);
        break;
    case While_kind: forget(tr, s->v.While.test); break;
    case If_kind: forget(tr, s->v.If.test); break;
    case Expr_kind: forget(tr, s->v.Expr.value); break;
    default: break;
    }
}

/* ------------------------------------------------------------ labels */

static const char *cmp_symbol(CmpOperator op)
{
    static const char *const s[] = { "==", "!=", "<", "<=", ">", ">=", "is", "is not",
                                     "in", "not in" };
    return s[op];
}

static const char *op_symbol(Operator op) { return operator_symbol(op); }

static void value_text(char *buf, size_t size, Object *o)
{
    object_repr(o, buf, size);
}

/* A node's title: its kind and what tells it apart, like "Name n". */
static void expr_title(char *buf, size_t size, const Expr *e)
{
    switch (e->kind) {
    case Name_kind:
        snprintf(buf, size, "Name %s", e->v.Name.id);
        break;
    case Constant_kind:
        if (e->v.Constant.kind == CONST_INT)
            snprintf(buf, size, "Constant %.*s", e->v.Constant.len, e->v.Constant.s);
        else
            snprintf(buf, size, "Constant %s", e->v.Constant.kind == CONST_TRUE ? "True" :
                     e->v.Constant.kind == CONST_FALSE ? "False" : "None");
        break;
    case BinOp_kind:
        snprintf(buf, size, "BinOp %s", op_symbol(e->v.BinOp.op));
        break;
    case UnaryOp_kind:
        snprintf(buf, size, "UnaryOp %s", unary_operator_name(e->v.UnaryOp.op));
        break;
    case Compare_kind:
        snprintf(buf, size, "Compare %s", cmp_symbol(e->v.Compare.ops.items[0]));
        break;
    case BoolOp_kind:
        snprintf(buf, size, "BoolOp %s", e->v.BoolOp.op == And ? "and" : "or");
        break;
    case Call_kind:
        if (e->v.Call.func->kind == Name_kind)
            snprintf(buf, size, "Call %s", e->v.Call.func->v.Name.id);
        else            /* xs.append(v): the function is an Attribute */
            snprintf(buf, size, "Call .%s", e->v.Call.func->v.Attribute.attr);
        break;
    default:
        snprintf(buf, size, "%s", expr_kind_name(e->kind));
    }
}

static void call_label(char *buf, size_t size, const ECall *c)
{
    if (c->stmt) {
        snprintf(buf, size, "exec_stmt(%s)", stmt_kind_name(c->stmt->kind));
    } else {
        char t[64];
        expr_title(t, sizeof t, c->expr);
        snprintf(buf, size, "eval(%s)", t);
    }
}

/* ------------------------------------------------------------- trees */

static void node(ETrace *tr, const Expr *e, const char *edge, const EStep *now);

static void open_node(ETrace *tr, const char *title, const char *sub, const char *edge,
                      const char *mark)
{
    FILE *out = tr->out;
    fputs("{\"t\": ", out);
    json_cstr(out, title);
    if (sub && *sub) {
        fputs(", \"s\": ", out);
        json_cstr(out, sub);
    }
    if (edge) {
        fputs(", \"e\": ", out);
        json_cstr(out, edge);
    }
    if (mark)
        fprintf(out, ", \"c\": \"%s\"", mark);
}

static void kids(ETrace *tr, const Expr *const *items, const char *const *edges, int n,
                 const EStep *now)
{
    if (!n)
        return;
    fputs(", \"k\": [", tr->out);
    for (int i = 0; i < n; i++) {
        fputs(i ? ", " : "", tr->out);
        node(tr, items[i], edges[i], now);
    }
    fputc(']', tr->out);
}

/* An expression node: title, its value once known, children. */
static void node(ETrace *tr, const Expr *e, const char *edge, const EStep *now)
{
    char title[64], sub[48] = "";
    expr_title(title, sizeof title, e);
    const Known *k = known(tr, e);
    if (k)
        snprintf(sub, sizeof sub, "= %s", k->text);
    const char *mark = NULL;
    if (now->kind == ESTEP_VALUE && now->expr == e)
        mark = "new";
    else if (tr->depth && tr->calls[tr->depth - 1].expr == e)
        mark = "on";
    open_node(tr, title, sub, edge, mark);

    const Expr *items[8];
    const char *edges[8];
    int n = 0;
    switch (e->kind) {
    case BinOp_kind:
        items[n] = e->v.BinOp.left; edges[n++] = "left";
        items[n] = e->v.BinOp.right; edges[n++] = "right";
        break;
    case UnaryOp_kind:
        items[n] = e->v.UnaryOp.operand; edges[n++] = "operand";
        break;
    case Compare_kind:
        items[n] = e->v.Compare.left; edges[n++] = "left";
        for (int i = 0; i < e->v.Compare.comparators.n && n < 8; i++) {
            items[n] = e->v.Compare.comparators.items[i];
            edges[n++] = "";
        }
        break;
    case BoolOp_kind:
        for (int i = 0; i < e->v.BoolOp.values.n && n < 8; i++) {
            items[n] = e->v.BoolOp.values.items[i];
            edges[n++] = "";
        }
        break;
    case IfExp_kind:
        items[n] = e->v.IfExp.test; edges[n++] = "test";
        items[n] = e->v.IfExp.body; edges[n++] = "body";
        items[n] = e->v.IfExp.orelse; edges[n++] = "orelse";
        break;
    case Call_kind:
        for (int i = 0; i < e->v.Call.args.n && n < 8; i++) {
            items[n] = e->v.Call.args.items[i];
            edges[n++] = "";
        }
        break;
    default:
        break;
    }
    kids(tr, items, edges, n, now);
    fputc('}', tr->out);
}

/* The innermost statement running, as the root of the tree, with the
   expressions it evaluates under it. */
static void statement_tree(ETrace *tr, const Stmt *s, const EStep *now)
{
    const Expr *items[2];
    const char *edges[2];
    int n = 0;
    char sub[64] = "";
    switch (s->kind) {
    case Assign_kind:
        if (s->v.Assign.targets.items[0]->kind == Name_kind)
            snprintf(sub, sizeof sub, "to %s", s->v.Assign.targets.items[0]->v.Name.id);
        else
            snprintf(sub, sizeof sub, "to an item");
        items[n] = s->v.Assign.value; edges[n++] = "value";
        break;
    case AugAssign_kind:
        snprintf(sub, sizeof sub, "%s=", op_symbol(s->v.AugAssign.op));
        items[n] = s->v.AugAssign.target; edges[n++] = "target";
        items[n] = s->v.AugAssign.value; edges[n++] = "value";
        break;
    case While_kind:
        items[n] = s->v.While.test; edges[n++] = "test";
        break;
    case If_kind:
        items[n] = s->v.If.test; edges[n++] = "test";
        break;
    case Expr_kind:
        items[n] = s->v.Expr.value; edges[n++] = "value";
        break;
    default:
        break;
    }
    bool on = tr->depth && tr->calls[tr->depth - 1].stmt == s;
    open_node(tr, stmt_kind_name(s->kind), sub, NULL, on ? "on" : NULL);
    kids(tr, items, edges, n, now);
    fputc('}', tr->out);
}

/* ------------------------------------------------------------ frames */

static int current_line(const ETrace *tr)
{
    if (!tr->depth)
        return 0;
    const ECall *c = &tr->calls[tr->depth - 1];
    return c->stmt ? c->stmt->pos.lineno : c->expr->pos.lineno;
}

static void frame(ETrace *tr, const Eval *ev, const char *caption, const EStep *now)
{
    FILE *out = tr->out;
    char buf[160];
    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, caption);

    fputs(",\n \"lines\": [", out);
    int line = current_line(tr);
    for (int i = 1; i <= tr->nlines; i++) {
        int indent, len;
        const char *s = line_text(tr, i, &indent, &len);
        fprintf(out, "%s\n   {\"pre\": [], \"indent\": %d, \"code\": {\"t\": ", i > 1 ? "," : "",
                indent);
        json_str(out, s, len);
        fprintf(out, "%s}, \"post\": []}", i == line ? ", \"c\": \"on\"" : "");
    }

    fputs("],\n \"calls\": [", out);
    for (int i = 0; i < tr->depth; i++) {
        call_label(buf, sizeof buf, &tr->calls[i]);
        fputs(i ? ", {\"t\": " : "{\"t\": ", out);
        json_cstr(out, buf);
        fputs(i == tr->depth - 1 ? ", \"c\": \"on\"}" : "}", out);
    }

    fputs("],\n \"rows\": [{\"label\": ", out);
    json_cstr(out, eval_had_vars(ev) ? "variables" : "variables: none yet");
    fputs(", \"items\": [", out);
    int64_t pos = 0;
    const char *vname;
    Object *value;
    for (int i = 0; eval_next_var(ev, &pos, &vname, &value); i++) {
        char v[40];
        value_text(v, sizeof v, value);
        snprintf(buf, sizeof buf, "%s = %s", vname, v);
        fputs(i ? ", {\"t\": " : "{\"t\": ", out);
        json_cstr(out, buf);
        fputs(tr->changed && strcmp(tr->changed, vname) == 0 ? ", \"c\": \"new\"}" : "}", out);
    }
    fputs("]},\n   {\"label\": ", out);
    json_cstr(out, tr->nprinted ? "printed" : "printed: nothing yet");
    fputs(", \"items\": [", out);
    for (int i = 0; i < tr->nprinted; i++) {
        fputs(i ? ", {\"t\": " : "{\"t\": ", out);
        json_cstr(out, tr->printed[i]);
        bool fresh = now && now->kind == ESTEP_PRINT && i == tr->nprinted - 1;
        fputs(fresh ? ", \"c\": \"new\"}" : "}", out);
    }

    fputs("]}],\n \"trees\": [", out);
    const Stmt *s = NULL;
    for (int i = tr->depth - 1; i >= 0 && !s; i--)
        s = tr->calls[i].stmt;
    if (s && now)
        statement_tree(tr, s, now);
    fputs("]}", out);
}

static const char *truth(Object *v) { return v == True ? "true" : "false"; }

void etrace_step(void *ctx, const Eval *ev, const EStep *s)
{
    ETrace *tr = ctx;
    char caption[300], title[64];
    tr->changed = NULL;
    switch (s->kind) {
    case ESTEP_CALL:
        if (tr->depth < ETRACE_DEPTH)
            tr->calls[tr->depth] = (ECall){ s->stmt, s->expr };
        tr->depth++;
        if (s->expr) {
            forget(tr, s->expr);
            tr->expressions++;
            return;
        }
        forget_stmt(tr, s->stmt);
        tr->statements++;
        snprintf(caption, sizeof caption, "exec_stmt() runs the %s on line %d.",
                 stmt_kind_name(s->stmt->kind), s->stmt->pos.lineno);
        break;
    case ESTEP_RETURN:
        tr->depth--;
        return;
    case ESTEP_VALUE: {
        const Expr *e = s->expr;
        char v[40];
        value_text(v, sizeof v, s->value);
        if (tr->nknown < ETRACE_KNOWN) {
            tr->known[tr->nknown].expr = e;
            snprintf(tr->known[tr->nknown++].text, sizeof tr->known[0].text, "%s", v);
        }
        const Known *a, *b;
        switch (e->kind) {
        case Name_kind:
            snprintf(caption, sizeof caption, "eval() looks up %s: %s.", e->v.Name.id, v);
            break;
        case Constant_kind:
            if (e->v.Constant.kind == CONST_INT)
                snprintf(caption, sizeof caption, "eval() makes an int object for the "
                         "constant: %s.", v);
            else
                snprintf(caption, sizeof caption, "eval() returns the static object %s.", v);
            break;
        case BinOp_kind:
            a = known(tr, e->v.BinOp.left);
            b = known(tr, e->v.BinOp.right);
            snprintf(caption, sizeof caption, "Both operands are ready, and binop() computes "
                     "%s %s %s = %s.", a ? a->text : "?", op_symbol(e->v.BinOp.op),
                     b ? b->text : "?", v);
            break;
        case Compare_kind:
            a = known(tr, e->v.Compare.left);
            b = known(tr, e->v.Compare.comparators.items[0]);
            if (e->v.Compare.ops.n == 1 && a && b)
                snprintf(caption, sizeof caption, "%s %s %s is %s.", a->text,
                         cmp_symbol(e->v.Compare.ops.items[0]), b->text, v);
            else
                snprintf(caption, sizeof caption, "The comparison is %s.", v);
            break;
        default:
            expr_title(title, sizeof title, e);
            snprintf(caption, sizeof caption, "eval(%s) returns %s.", title, v);
        }
        break;
    }
    case ESTEP_STORE: {
        if (!s->value)
            return;             /* the variables released at the end */
        tr->changed = s->name;
        char v[40];
        value_text(v, sizeof v, s->value);
        const Stmt *st = tr->depth ? tr->calls[tr->depth - 1].stmt : NULL;
        const Known *a = st && st->kind == AugAssign_kind ? known(tr, st->v.AugAssign.target) : NULL;
        const Known *b = st && st->kind == AugAssign_kind ? known(tr, st->v.AugAssign.value) : NULL;
        if (a && b)
            snprintf(caption, sizeof caption, "binop() computes %s %s %s = %s, and store() "
                     "binds %s to it.", a->text, op_symbol(st->v.AugAssign.op), b->text, v,
                     s->name);
        else
            snprintf(caption, sizeof caption, "store() binds %s to %s.", s->name, v);
        break;
    }
    case ESTEP_PRINT:
        if (tr->nprinted < ETRACE_LINES)
            tr->printed[tr->nprinted++] = copy(s->text);
        snprintf(caption, sizeof caption, "print() writes %s.", s->text);
        break;
    case ESTEP_BRANCH:
        if (s->stmt->kind == While_kind)
            snprintf(caption, sizeof caption, "The test is %s: %s.", truth(s->value),
                     s->value == True ? "the body runs, then the test again"
                                      : "the loop ends");
        else
            snprintf(caption, sizeof caption, "The test is %s: %s.", truth(s->value),
                     s->value == True ? "the body runs" : "the else part runs");
        break;
    case ESTEP_ERROR:
        snprintf(caption, sizeof caption, "The program stops: %s.", s->text);
        break;
    }
    frame(tr, ev, caption, s);
}

void etrace_end(ETrace *tr, const Eval *ev)
{
    char summary[200];
    snprintf(summary, sizeof summary, "%s%d statements run, %d expressions evaluated.",
             ev->error ? "Stopped with an error. " : "The program has ended: ",
             tr->statements, tr->expressions);
    frame(tr, ev, summary, NULL);
    fputs("\n]}\n", tr->out);
    for (int i = 0; i < tr->nprinted; i++)
        free(tr->printed[i]);
}

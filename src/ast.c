/* Names of node kinds and operators, and the tree printer behind --ast.
 *
 * ast_dump() reproduces Lib/ast.py's dump(tree, indent=2): a node whose
 * fields are all "simple" (a string, a number, an empty node like Load())
 * and number at most three goes on one line, any other node puts each field
 * on its own line. As in Python 3.15, fields that are None or empty lists,
 * and ctx=Load(), are left out.
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "literal.h"

static const char *const operator_names[] = {
    "Add", "Sub", "Mult", "MatMult", "Div", "Mod", "Pow", "LShift", "RShift",
    "BitOr", "BitXor", "BitAnd", "FloorDiv",
};
static const char *const unary_names[] = { "Invert", "Not", "UAdd", "USub" };
static const char *const cmp_names[] = {
    "Eq", "NotEq", "Lt", "LtE", "Gt", "GtE", "Is", "IsNot", "In", "NotIn",
};
static const char *const expr_names[] = {
    "BoolOp", "BinOp", "UnaryOp", "IfExp", "Dict", "Set", "Compare", "Call",
    "Constant", "Attribute", "Subscript", "Name", "List", "Tuple", "Slice",
};

const char *operator_name(Operator op) { return operator_names[op]; }

static const char *const operator_symbols[] = {
    "+", "-", "*", "@", "/", "%", "**", "<<", ">>", "|", "^", "&", "//"
};

const char *operator_symbol(Operator op) { return operator_symbols[op]; }
const char *unary_operator_name(UnaryOperator op) { return unary_names[op]; }
const char *cmp_operator_name(CmpOperator op) { return cmp_names[op]; }
static const char *const stmt_names[] = {
    "FunctionDef", "Return", "Assign", "AugAssign", "While", "If", "Expr",
    "Pass", "Break", "Continue", "Delete", "Import",
};

const char *expr_kind_name(ExprKind kind) { return expr_names[kind]; }
const char *stmt_kind_name(StmtKind kind) { return stmt_names[kind]; }

/* ------------------------------------------------------------ strings */

/* A growable, NUL-terminated string. */
typedef struct { char *s; size_t len, cap; } Str;

static void str_add(Str *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        while (b->len + n + 1 > b->cap)
            b->cap = b->cap ? 2 * b->cap : 64;
        b->s = realloc(b->s, b->cap);
        if (!b->s) {
            perror("minipy");
            exit(2);
        }
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = '\0';
}

static void str_cat(Str *b, const char *s) { str_add(b, s, strlen(s)); }

static char *xstrndup(const char *s, size_t n)
{
    Str b = { 0 };
    str_add(&b, s, n);
    return b.s;
}

static char *xstrdup(const char *s) { return xstrndup(s, strlen(s)); }

/* -------------------------------------------------------------- dump */

/* One formatted field: "name=value", and whether the value was simple. */
typedef struct { const char *name; char *value; bool simple; } Field;

typedef struct {
    Field f[12];
    int n;
    int level;          /* the node's level, as in ast.py's _format */
    int attributes;
} Node;

static char *format_expr(const Expr *e, int level, bool *simple, int attributes);

static void field(Node *nd, const char *name, char *value, bool simple)
{
    nd->f[nd->n++] = (Field){ name, value, simple };
}

static void prim(Node *nd, const char *name, const char *text)
{
    field(nd, name, xstrdup(text), true);
}

static void child(Node *nd, const char *name, const Expr *e)
{
    bool simple;
    if (e) {
        char *v = format_expr(e, nd->level, &simple, nd->attributes);
        field(nd, name, v, simple);
    }
}

/* "Add()", "Load()": a node with no fields is simple. */
static void empty_node(Node *nd, const char *name, const char *cls)
{
    Str b = { 0 };
    str_cat(&b, cls);
    str_cat(&b, "()");
    field(nd, name, b.s, true);
}

static void indent_to(Str *b, int level)
{
    for (int i = 0; i < level; i++)
        str_cat(b, "  ");
}

/* A non-empty list is never simple; an empty one is left out. As in ast.py,
   a list is one level deeper than its node, and its items (formatted by the
   caller with item_level()) one deeper still. */
static void list_of(Node *nd, const char *name, char **items, int n)
{
    if (n == 0) {
        free(items);
        return;
    }
    Str b = { 0 };
    str_cat(&b, "[\n");
    indent_to(&b, nd->level + 1);
    for (int i = 0; i < n; i++) {
        if (i > 0) {
            str_cat(&b, ",\n");
            indent_to(&b, nd->level + 1);
        }
        str_cat(&b, items[i]);
        free(items[i]);
    }
    str_cat(&b, "]");
    free(items);
    field(nd, name, b.s, false);
}

static int item_level(const Node *nd) { return nd->level + 1; }

static char **alloc_items(int n)
{
    char **items = calloc((size_t)(n > 0 ? n : 1), sizeof *items);
    if (!items) {
        perror("minipy");
        exit(2);
    }
    return items;
}

static void expr_list(Node *nd, const char *name, ExprList l)
{
    char **items = alloc_items(l.n);
    bool simple;
    for (int i = 0; i < l.n; i++)
        items[i] = format_expr(l.items[i], item_level(nd), &simple, nd->attributes);
    list_of(nd, name, items, l.n);
}

static void position(Node *nd, Pos p)
{
    if (!nd->attributes)
        return;
    char buf[4][16];
    snprintf(buf[0], sizeof buf[0], "%d", p.lineno);
    snprintf(buf[1], sizeof buf[1], "%d", p.col_offset);
    snprintf(buf[2], sizeof buf[2], "%d", p.end_lineno);
    snprintf(buf[3], sizeof buf[3], "%d", p.end_col_offset);
    prim(nd, "lineno", buf[0]);
    prim(nd, "col_offset", buf[1]);
    prim(nd, "end_lineno", buf[2]);
    prim(nd, "end_col_offset", buf[3]);
}

/* ast.py: if all fields are simple and there are at most 3, one line;
   otherwise one field per line, indented to the node's level. */
static char *finish(Node *nd, const char *cls, bool *simple)
{
    bool allsimple = true;
    for (int i = 0; i < nd->n; i++)
        allsimple = allsimple && nd->f[i].simple;
    Str b = { 0 };
    str_cat(&b, cls);
    str_cat(&b, "(");
    bool one_line = allsimple && nd->n <= 3;
    if (!one_line) {
        str_cat(&b, "\n");
        indent_to(&b, nd->level);
    }
    for (int i = 0; i < nd->n; i++) {
        if (i > 0) {
            str_cat(&b, one_line ? ", " : ",\n");
            if (!one_line)
                indent_to(&b, nd->level);
        }
        str_cat(&b, nd->f[i].name);
        str_cat(&b, "=");
        str_cat(&b, nd->f[i].value);
        free(nd->f[i].value);
    }
    str_cat(&b, ")");
    *simple = one_line && nd->n == 0;
    return b.s;
}

static void ctx(Node *nd, ExprContext c)
{
    if (c == Store)
        empty_node(nd, "ctx", "Store");
    else if (c == Del)
        empty_node(nd, "ctx", "Del");
}

static void constant(Node *nd, const Expr *e)
{
    char buf[64];
    switch (e->v.Constant.kind) {
    case CONST_INT: {
        /* The digits as written, minus leading zeros ("00" is 0). */
        const char *s = e->v.Constant.s;
        int len = e->v.Constant.len;
        while (len > 1 && *s == '0') {
            s++;
            len--;
        }
        field(nd, "value", xstrndup(s, (size_t)len), true);
        return;
    }
    case CONST_FLOAT:
        float_repr(buf, sizeof buf, e->v.Constant.f);
        prim(nd, "value", buf);
        return;
    case CONST_STR:
        field(nd, "value", str_repr(e->v.Constant.s, e->v.Constant.len), true);
        return;
    case CONST_TRUE: prim(nd, "value", "True"); return;
    case CONST_FALSE: prim(nd, "value", "False"); return;
    case CONST_NONE: prim(nd, "value", "None"); return;
    case CONST_ELLIPSIS: prim(nd, "value", "Ellipsis"); return;
    }
}

static char *format_keyword(const Keyword *k, int level, int attributes)
{
    Node nd = { .level = level + 1, .attributes = attributes };
    bool simple;
    field(&nd, "arg", str_repr(k->arg, (int)strlen(k->arg)), true);
    child(&nd, "value", k->value);
    position(&nd, k->pos);
    return finish(&nd, "keyword", &simple);
}

static char *format_expr(const Expr *e, int level, bool *simple, int attributes)
{
    Node nd = { .level = level + 1, .attributes = attributes };
    switch (e->kind) {
    case BoolOp_kind:
        empty_node(&nd, "op", e->v.BoolOp.op == And ? "And" : "Or");
        expr_list(&nd, "values", e->v.BoolOp.values);
        break;
    case BinOp_kind:
        child(&nd, "left", e->v.BinOp.left);
        empty_node(&nd, "op", operator_name(e->v.BinOp.op));
        child(&nd, "right", e->v.BinOp.right);
        break;
    case UnaryOp_kind:
        empty_node(&nd, "op", unary_operator_name(e->v.UnaryOp.op));
        child(&nd, "operand", e->v.UnaryOp.operand);
        break;
    case IfExp_kind:
        child(&nd, "test", e->v.IfExp.test);
        child(&nd, "body", e->v.IfExp.body);
        child(&nd, "orelse", e->v.IfExp.orelse);
        break;
    case Dict_kind:
        expr_list(&nd, "keys", e->v.Dict.keys);
        expr_list(&nd, "values", e->v.Dict.values);
        break;
    case Set_kind:
        expr_list(&nd, "elts", e->v.Set.elts);
        break;
    case Compare_kind: {
        child(&nd, "left", e->v.Compare.left);
        char **ops = alloc_items(e->v.Compare.ops.n);
        for (int i = 0; i < e->v.Compare.ops.n; i++) {
            Str b = { 0 };
            str_cat(&b, cmp_operator_name(e->v.Compare.ops.items[i]));
            str_cat(&b, "()");
            ops[i] = b.s;
        }
        list_of(&nd, "ops", ops, e->v.Compare.ops.n);
        expr_list(&nd, "comparators", e->v.Compare.comparators);
        break;
    }
    case Call_kind: {
        child(&nd, "func", e->v.Call.func);
        expr_list(&nd, "args", e->v.Call.args);
        KeywordList kw = e->v.Call.keywords;
        char **items = alloc_items(kw.n);
        for (int i = 0; i < kw.n; i++)
            items[i] = format_keyword(kw.items[i], item_level(&nd), attributes);
        list_of(&nd, "keywords", items, kw.n);
        break;
    }
    case Constant_kind:
        constant(&nd, e);
        break;
    case Attribute_kind:
        child(&nd, "value", e->v.Attribute.value);
        field(&nd, "attr", str_repr(e->v.Attribute.attr, (int)strlen(e->v.Attribute.attr)), true);
        ctx(&nd, e->v.Attribute.ctx);
        break;
    case Subscript_kind:
        child(&nd, "value", e->v.Subscript.value);
        child(&nd, "slice", e->v.Subscript.slice);
        ctx(&nd, e->v.Subscript.ctx);
        break;
    case Name_kind:
        field(&nd, "id", str_repr(e->v.Name.id, (int)strlen(e->v.Name.id)), true);
        ctx(&nd, e->v.Name.ctx);
        break;
    case List_kind:
        expr_list(&nd, "elts", e->v.List.elts);
        ctx(&nd, e->v.List.ctx);
        break;
    case Tuple_kind:
        expr_list(&nd, "elts", e->v.Tuple.elts);
        ctx(&nd, e->v.Tuple.ctx);
        break;
    case Slice_kind:
        child(&nd, "lower", e->v.Slice.lower);
        child(&nd, "upper", e->v.Slice.upper);
        child(&nd, "step", e->v.Slice.step);
        break;
    }
    position(&nd, e->pos);
    return finish(&nd, expr_kind_name(e->kind), simple);
}

static char *format_stmt(const Stmt *s, int level, int attributes);

static void stmt_list(Node *nd, const char *name, StmtList l)
{
    char **items = alloc_items(l.n);
    for (int i = 0; i < l.n; i++)
        items[i] = format_stmt(l.items[i], item_level(nd), nd->attributes);
    list_of(nd, name, items, l.n);
}

/* arguments(args=[arg(arg='a'), ...], defaults=[...]). An arguments node
   has no position; each arg has one. */
static char *format_arguments(const Arguments *a, int level, bool *simple, int attributes)
{
    Node nd = { .level = level + 1, .attributes = attributes };
    char **items = alloc_items(a->args.n);
    for (int i = 0; i < a->args.n; i++) {
        const Arg *arg = a->args.items[i];
        Node an = { .level = item_level(&nd) + 1, .attributes = attributes };
        bool s;
        field(&an, "arg", str_repr(arg->arg, (int)strlen(arg->arg)), true);
        position(&an, arg->pos);
        items[i] = finish(&an, "arg", &s);
    }
    list_of(&nd, "args", items, a->args.n);
    expr_list(&nd, "defaults", a->defaults);
    return finish(&nd, "arguments", simple);
}

static char *format_stmt(const Stmt *s, int level, int attributes)
{
    Node nd = { .level = level + 1, .attributes = attributes };
    bool simple;
    switch (s->kind) {
    case FunctionDef_kind: {
        field(&nd, "name", str_repr(s->v.FunctionDef.name, (int)strlen(s->v.FunctionDef.name)), true);
        char *args = format_arguments(s->v.FunctionDef.args, nd.level, &simple, attributes);
        field(&nd, "args", args, simple);
        stmt_list(&nd, "body", s->v.FunctionDef.body);
        break;
    }
    case Return_kind:
        child(&nd, "value", s->v.Return.value);
        break;
    case Assign_kind:
        expr_list(&nd, "targets", s->v.Assign.targets);
        child(&nd, "value", s->v.Assign.value);
        break;
    case Delete_kind:
        expr_list(&nd, "targets", s->v.Delete.targets);
        break;
    case AugAssign_kind:
        child(&nd, "target", s->v.AugAssign.target);
        empty_node(&nd, "op", operator_name(s->v.AugAssign.op));
        child(&nd, "value", s->v.AugAssign.value);
        break;
    case While_kind:
        child(&nd, "test", s->v.While.test);
        stmt_list(&nd, "body", s->v.While.body);
        stmt_list(&nd, "orelse", s->v.While.orelse);
        break;
    case If_kind:
        child(&nd, "test", s->v.If.test);
        stmt_list(&nd, "body", s->v.If.body);
        stmt_list(&nd, "orelse", s->v.If.orelse);
        break;
    case Expr_kind:
        child(&nd, "value", s->v.Expr.value);
        break;
    case Import_kind: {
        /* is_lazy is 3.15's: 1 for PEP 810's "lazy import", which minipy
           does not parse. */
        char **items = alloc_items(s->v.Import.names.n);
        for (int i = 0; i < s->v.Import.names.n; i++) {
            const Alias *a = s->v.Import.names.items[i];
            Node an = { .level = item_level(&nd) + 1, .attributes = attributes };
            bool simple_alias;
            field(&an, "name", str_repr(a->name, (int)strlen(a->name)), true);
            position(&an, a->pos);
            items[i] = finish(&an, "alias", &simple_alias);
        }
        list_of(&nd, "names", items, s->v.Import.names.n);
        prim(&nd, "is_lazy", "0");
        break;
    }
    case Pass_kind: case Break_kind: case Continue_kind:
        break;
    }
    position(&nd, s->pos);
    return finish(&nd, stmt_kind_name(s->kind), &simple);
}

void ast_dump(FILE *out, const Module *m, int attributes)
{
    Node nd = { .level = 1, .attributes = attributes };
    bool simple;
    stmt_list(&nd, "body", m->body);
    char *s = finish(&nd, "Module", &simple);
    fputs(s, out);
    fputc('\n', out);
    free(s);
}

/* The tree-walking evaluator: see eval.h.
 *
 * exec_stmt() runs one statement and eval() computes one expression. Each
 * is a switch on the node's kind that calls itself on the node's children,
 * so the C call stack follows the shape of the tree.
 */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "eval.h"

void eval_init(Eval *ev, FILE *out)
{
    memset(ev, 0, sizeof *ev);
    ev->out = out;
}

void eval_free(Eval *ev)
{
    free(ev->vars);
}

static void step(Eval *ev, EStep s)
{
    if (ev->hook)
        ev->hook(ev->hook_ctx, ev, &s);
}

/* Report an error at a node's position; only the first one is kept. */
static bool fail(Eval *ev, Pos pos, const char *fmt, ...)
{
    if (ev->error)
        return false;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(ev->error_buf, sizeof ev->error_buf, fmt, ap);
    va_end(ap);
    ev->error = ev->error_buf;
    ev->error_line = pos.lineno;
    ev->error_col = pos.col_offset;
    step(ev, (EStep){ .kind = ESTEP_ERROR, .text = ev->error });
    return false;
}

/* ------------------------------------------------------------ checking */

/* The value of an int literal, from its digits. False if it does not fit. */
static bool literal_value(const Expr *e, int64_t *out)
{
    int64_t v = 0;
    for (int i = 0; i < e->v.Constant.len; i++) {
        int d = e->v.Constant.s[i] - '0';
        if (v > (INT64_MAX - d) / 10)
            return false;
        v = v * 10 + d;
    }
    *out = v;
    return true;
}

static bool is_print(const Expr *e)
{
    return e->kind == Call_kind && e->v.Call.func->kind == Name_kind &&
           strcmp(e->v.Call.func->v.Name.id, "print") == 0;
}

static bool check_expr(Eval *ev, const Expr *e, bool used);

static bool check_list(Eval *ev, ExprList l)
{
    for (int i = 0; i < l.n; i++)
        if (!check_expr(ev, l.items[i], true))
            return false;
    return true;
}

static const char *cmp_word(CmpOperator op)
{
    return op == Is ? "is" : op == IsNot ? "is not" : op == In ? "in" : "not in";
}

/* used: the expression's value is needed. Only a print() whose value is
   not needed can run, since print() returns None and there is no None. */
static bool check_expr(Eval *ev, const Expr *e, bool used)
{
    int64_t v;
    switch (e->kind) {
    case BoolOp_kind:
        return check_list(ev, e->v.BoolOp.values);
    case BinOp_kind:
        if (e->v.BinOp.op == Div)
            return fail(ev, e->pos, "'/' is not supported yet: it makes a float");
        if (e->v.BinOp.op == MatMult)
            return fail(ev, e->pos, "'@' is not supported");
        return check_expr(ev, e->v.BinOp.left, true) && check_expr(ev, e->v.BinOp.right, true);
    case UnaryOp_kind:
        return check_expr(ev, e->v.UnaryOp.operand, true);
    case IfExp_kind:
        return check_expr(ev, e->v.IfExp.test, true) && check_expr(ev, e->v.IfExp.body, true) &&
               check_expr(ev, e->v.IfExp.orelse, true);
    case Compare_kind:
        for (int i = 0; i < e->v.Compare.ops.n; i++) {
            CmpOperator op = e->v.Compare.ops.items[i];
            if (op == Is || op == IsNot || op == In || op == NotIn)
                return fail(ev, e->pos, "'%s' is not supported yet", cmp_word(op));
        }
        return check_expr(ev, e->v.Compare.left, true) && check_list(ev, e->v.Compare.comparators);
    case Constant_kind:
        switch (e->v.Constant.kind) {
        case CONST_INT:
            if (!literal_value(e, &v))
                return fail(ev, e->pos, "this int does not fit in 64 bits");
            return true;
        case CONST_TRUE: case CONST_FALSE:
            return true;
        case CONST_FLOAT: return fail(ev, e->pos, "floats are not supported yet");
        case CONST_STR: return fail(ev, e->pos, "strings are not supported yet");
        case CONST_NONE: return fail(ev, e->pos, "None is not supported yet");
        case CONST_ELLIPSIS: return fail(ev, e->pos, "'...' is not supported yet");
        }
        return true;
    case Name_kind:
        return true;
    case Call_kind:
        if (!is_print(e))
            return fail(ev, e->pos, "calls are not supported yet, except print()");
        if (used)
            return fail(ev, e->pos, "print() returns None, and there is no None yet");
        if (e->v.Call.keywords.n)
            return fail(ev, e->pos, "keyword arguments are not supported yet");
        return check_list(ev, e->v.Call.args);
    case Dict_kind: case Set_kind: case List_kind: case Tuple_kind:
        return fail(ev, e->pos, "%s displays are not supported yet",
                    e->kind == Dict_kind ? "dict" : e->kind == Set_kind ? "set" :
                    e->kind == List_kind ? "list" : "tuple");
    case Attribute_kind:
        return fail(ev, e->pos, "attributes are not supported yet");
    case Subscript_kind: case Slice_kind:
        return fail(ev, e->pos, "subscripts are not supported yet");
    }
    return true;
}

static bool check_body(Eval *ev, StmtList body, int loops);

/* loops: how many while loops the statement is inside. The messages for
   return, break and continue in the wrong place are CPython's, which
   makes the same checks when it compiles. */
static bool check_stmt(Eval *ev, const Stmt *s, int loops)
{
    switch (s->kind) {
    case FunctionDef_kind:
        return fail(ev, s->pos, "'def' is not supported yet");
    case Return_kind:
        return fail(ev, s->pos, "'return' outside function");
    case Break_kind:
        return loops ? true : fail(ev, s->pos, "'break' outside loop");
    case Continue_kind:
        return loops ? true : fail(ev, s->pos, "'continue' not properly in loop");
    case Pass_kind:
        return true;
    case Assign_kind:
        for (int i = 0; i < s->v.Assign.targets.n; i++)
            if (s->v.Assign.targets.items[i]->kind != Name_kind)
                return fail(ev, s->v.Assign.targets.items[i]->pos,
                            "only names can be assigned to yet");
        return check_expr(ev, s->v.Assign.value, true);
    case AugAssign_kind:
        if (s->v.AugAssign.target->kind != Name_kind)
            return fail(ev, s->v.AugAssign.target->pos, "only names can be assigned to yet");
        if (s->v.AugAssign.op == Div)
            return fail(ev, s->pos, "'/=' is not supported yet: it makes a float");
        if (s->v.AugAssign.op == MatMult)
            return fail(ev, s->pos, "'@=' is not supported");
        return check_expr(ev, s->v.AugAssign.value, true);
    case While_kind:
        return check_expr(ev, s->v.While.test, true) &&
               check_body(ev, s->v.While.body, loops + 1) &&
               check_body(ev, s->v.While.orelse, loops);
    case If_kind:
        return check_expr(ev, s->v.If.test, true) && check_body(ev, s->v.If.body, loops) &&
               check_body(ev, s->v.If.orelse, loops);
    case Expr_kind:
        return check_expr(ev, s->v.Expr.value, false);
    }
    return true;
}

static bool check_body(Eval *ev, StmtList body, int loops)
{
    for (int i = 0; i < body.n; i++)
        if (!check_stmt(ev, body.items[i], loops))
            return false;
    return true;
}

bool eval_check(Eval *ev, const Module *m)
{
    return check_body(ev, m->body, 0);
}

/* ----------------------------------------------------------- variables */

static Var *lookup(Eval *ev, const char *name)
{
    for (int i = 0; i < ev->nvars; i++)
        if (strcmp(ev->vars[i].name, name) == 0)
            return &ev->vars[i];
    return NULL;
}

static void store(Eval *ev, const char *name, int64_t value)
{
    Var *v = lookup(ev, name);
    if (!v) {
        if (ev->nvars == ev->cap) {
            ev->cap = ev->cap ? 2 * ev->cap : 16;
            ev->vars = realloc(ev->vars, sizeof *ev->vars * (size_t)ev->cap);
            if (!ev->vars) {
                perror("minipy");
                exit(2);
            }
        }
        v = &ev->vars[ev->nvars++];
        v->name = name;
    }
    v->value = value;
    step(ev, (EStep){ .kind = ESTEP_STORE, .name = name, .value = value });
}

/* ---------------------------------------------------------- arithmetic */

/* Each operator on two int64_t values, as Python defines it, or an error.
   Signed overflow is undefined behaviour in C, so every check happens
   before the operation that could overflow. */

static bool overflow(Eval *ev, Pos pos)
{
    return fail(ev, pos, "OverflowError: result does not fit in 64 bits");
}

static bool mul_overflows(int64_t a, int64_t b)
{
    if (a > 0)
        return b > 0 ? a > INT64_MAX / b : b < INT64_MIN / a;
    if (b > 0)
        return a < INT64_MIN / b;
    return a != 0 && b < INT64_MAX / a;
}

static bool binop(Eval *ev, Pos pos, Operator op, int64_t a, int64_t b, int64_t *out)
{
    int64_t r;
    switch (op) {
    case Add:
        if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b))
            return overflow(ev, pos);
        *out = a + b;
        return true;
    case Sub:
        if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b))
            return overflow(ev, pos);
        *out = a - b;
        return true;
    case Mult:
        if (mul_overflows(a, b))
            return overflow(ev, pos);
        *out = a * b;
        return true;
    case FloorDiv:
    case Mod:
        if (b == 0)
            return fail(ev, pos, "ZeroDivisionError: division by zero");
        if (b == -1) {          /* INT64_MIN / -1 overflows in C */
            if (op == Mod) {
                *out = 0;
                return true;
            }
            if (a == INT64_MIN)
                return overflow(ev, pos);
            *out = -a;
            return true;
        }
        /* C rounds the quotient toward zero; Python rounds it down, and
           gives the remainder the sign of the divisor. */
        r = a % b;
        if (op == Mod) {
            *out = r != 0 && (r < 0) != (b < 0) ? r + b : r;
        } else {
            *out = a / b - (r != 0 && (r < 0) != (b < 0));
        }
        return true;
    case Pow:
        if (b < 0) {
            if (a == 0)
                return fail(ev, pos, "ZeroDivisionError: zero to a negative power");
            return fail(ev, pos, "a negative power is not supported yet: it makes a float");
        }
        r = 1;
        while (b > 0) {         /* square and multiply */
            if (b & 1) {
                if (mul_overflows(r, a))
                    return overflow(ev, pos);
                r *= a;
            }
            b >>= 1;
            if (b > 0) {
                if (mul_overflows(a, a))
                    return overflow(ev, pos);
                a *= a;
            }
        }
        *out = r;
        return true;
    case LShift:
        if (b < 0)
            return fail(ev, pos, "ValueError: negative shift count");
        if (a == 0) {
            *out = 0;
            return true;
        }
        if (b == 63 && a == -1) {
            *out = INT64_MIN;
            return true;
        }
        /* Shifting a negative number left is undefined in C: multiply. */
        if (b >= 63 || mul_overflows(a, (int64_t)1 << b))
            return overflow(ev, pos);
        *out = a * ((int64_t)1 << b);
        return true;
    case RShift:
        if (b < 0)
            return fail(ev, pos, "ValueError: negative shift count");
        if (b > 63)
            b = 63;
        /* Python rounds down. C leaves >> of a negative number to the
           compiler, so shift the non-negative -1 - a instead. */
        *out = a >= 0 ? a >> b : -1 - ((-1 - a) >> b);
        return true;
    case BitAnd: *out = a & b; return true;
    case BitOr:  *out = a | b; return true;
    case BitXor: *out = a ^ b; return true;
    case Div: case MatMult:
        break;                  /* refused by eval_check() */
    }
    return fail(ev, pos, "unsupported operator");
}

static bool compare(CmpOperator op, int64_t a, int64_t b)
{
    switch (op) {
    case Eq: return a == b;
    case NotEq: return a != b;
    case Lt: return a < b;
    case LtE: return a <= b;
    case Gt: return a > b;
    case GtE: return a >= b;
    default: return false;      /* is, in: refused by eval_check() */
    }
}

/* --------------------------------------------------------- expressions */

static bool eval(Eval *ev, const Expr *e, int64_t *out);

static bool eval_inner(Eval *ev, const Expr *e, int64_t *out)
{
    int64_t a, b;
    switch (e->kind) {
    case Constant_kind:
        if (e->v.Constant.kind == CONST_TRUE || e->v.Constant.kind == CONST_FALSE) {
            *out = e->v.Constant.kind == CONST_TRUE;
            return true;
        }
        return literal_value(e, out);
    case Name_kind: {
        Var *v = lookup(ev, e->v.Name.id);
        if (!v)
            return fail(ev, e->pos, "NameError: name '%s' is not defined", e->v.Name.id);
        *out = v->value;
        return true;
    }
    case BinOp_kind:
        return eval(ev, e->v.BinOp.left, &a) && eval(ev, e->v.BinOp.right, &b) &&
               binop(ev, e->pos, e->v.BinOp.op, a, b, out);
    case UnaryOp_kind:
        if (!eval(ev, e->v.UnaryOp.operand, &a))
            return false;
        switch (e->v.UnaryOp.op) {
        case USub:
            if (a == INT64_MIN)
                return overflow(ev, e->pos);
            *out = -a;
            return true;
        case UAdd: *out = a; return true;
        case Invert: *out = ~a; return true;
        case Not: *out = !a; return true;
        }
        return false;
    case BoolOp_kind:
        /* and: the first false operand, or the last; or: the first true
           one, or the last. Operands after it are not evaluated. */
        for (int i = 0; i < e->v.BoolOp.values.n; i++) {
            if (!eval(ev, e->v.BoolOp.values.items[i], out))
                return false;
            if ((e->v.BoolOp.op == And) == (*out == 0))
                return true;
        }
        return true;
    case Compare_kind:
        /* a < b < c is a < b and b < c, with b evaluated once. */
        if (!eval(ev, e->v.Compare.left, &a))
            return false;
        for (int i = 0; i < e->v.Compare.ops.n; i++) {
            if (!eval(ev, e->v.Compare.comparators.items[i], &b))
                return false;
            if (!compare(e->v.Compare.ops.items[i], a, b)) {
                *out = 0;
                return true;
            }
            a = b;
        }
        *out = 1;
        return true;
    case IfExp_kind:
        if (!eval(ev, e->v.IfExp.test, &a))
            return false;
        return eval(ev, a ? e->v.IfExp.body : e->v.IfExp.orelse, out);
    default:
        /* Calls, displays, attributes...: refused by eval_check(). */
        return fail(ev, e->pos, "cannot evaluate %s", expr_kind_name(e->kind));
    }
}

static bool eval(Eval *ev, const Expr *e, int64_t *out)
{
    step(ev, (EStep){ .kind = ESTEP_CALL, .expr = e });
    bool ok = eval_inner(ev, e, out);
    if (ok)
        step(ev, (EStep){ .kind = ESTEP_VALUE, .expr = e, .value = *out });
    step(ev, (EStep){ .kind = ESTEP_RETURN, .expr = e });
    return ok;
}

/* print(a, b): every argument is evaluated first, then the values are
   written in decimal, separated by spaces. */
static bool print(Eval *ev, const Expr *call)
{
    ExprList args = call->v.Call.args;
    int64_t *values = malloc(sizeof *values * (size_t)(args.n ? args.n : 1));
    if (!values) {
        perror("minipy");
        exit(2);
    }
    for (int i = 0; i < args.n; i++)
        if (!eval(ev, args.items[i], &values[i])) {
            free(values);
            return false;
        }
    char line[256];
    int n = 0;
    line[0] = '\0';
    for (int i = 0; i < args.n; i++) {
        if (ev->out)
            fprintf(ev->out, "%s%lld", i ? " " : "", (long long)values[i]);
        if (n < (int)sizeof line)       /* the trace's copy may be cut short */
            n += snprintf(line + n, sizeof line - (size_t)n, "%s%lld", i ? " " : "",
                          (long long)values[i]);
    }
    if (ev->out)
        fputc('\n', ev->out);
    free(values);
    step(ev, (EStep){ .kind = ESTEP_PRINT, .expr = call, .text = line });
    return true;
}

/* ---------------------------------------------------------- statements */

typedef enum { FLOW_NEXT, FLOW_BREAK, FLOW_CONTINUE, FLOW_ERROR } Flow;

static Flow exec_body(Eval *ev, StmtList body);

static Flow exec_inner(Eval *ev, const Stmt *s)
{
    int64_t v, old;
    switch (s->kind) {
    case Expr_kind:
        if (s->v.Expr.value->kind == Call_kind)     /* print(), the only call */
            return print(ev, s->v.Expr.value) ? FLOW_NEXT : FLOW_ERROR;
        return eval(ev, s->v.Expr.value, &v) ? FLOW_NEXT : FLOW_ERROR;
    case Assign_kind:
        /* a = b = value: evaluate once, store left to right. */
        if (!eval(ev, s->v.Assign.value, &v))
            return FLOW_ERROR;
        for (int i = 0; i < s->v.Assign.targets.n; i++)
            store(ev, s->v.Assign.targets.items[i]->v.Name.id, v);
        return FLOW_NEXT;
    case AugAssign_kind: {
        const Expr *target = s->v.AugAssign.target;
        if (!eval(ev, target, &old) || !eval(ev, s->v.AugAssign.value, &v) ||
            !binop(ev, s->pos, s->v.AugAssign.op, old, v, &v))
            return FLOW_ERROR;
        store(ev, target->v.Name.id, v);
        return FLOW_NEXT;
    }
    case If_kind:
        if (!eval(ev, s->v.If.test, &v))
            return FLOW_ERROR;
        step(ev, (EStep){ .kind = ESTEP_BRANCH, .stmt = s, .value = v });
        return exec_body(ev, v ? s->v.If.body : s->v.If.orelse);
    case While_kind:
        for (;;) {
            if (!eval(ev, s->v.While.test, &v))
                return FLOW_ERROR;
            step(ev, (EStep){ .kind = ESTEP_BRANCH, .stmt = s, .value = v });
            if (!v)     /* the loop ended without break: run the else part */
                return exec_body(ev, s->v.While.orelse);
            Flow f = exec_body(ev, s->v.While.body);
            if (f == FLOW_BREAK)
                return FLOW_NEXT;
            if (f == FLOW_ERROR)
                return FLOW_ERROR;
        }
    case Pass_kind:
        return FLOW_NEXT;
    case Break_kind:
        return FLOW_BREAK;
    case Continue_kind:
        return FLOW_CONTINUE;
    case FunctionDef_kind:
    case Return_kind:
        break;                  /* refused by eval_check() */
    }
    fail(ev, s->pos, "cannot run %s", stmt_kind_name(s->kind));
    return FLOW_ERROR;
}

static Flow exec_stmt(Eval *ev, const Stmt *s)
{
    step(ev, (EStep){ .kind = ESTEP_CALL, .stmt = s });
    Flow f = exec_inner(ev, s);
    step(ev, (EStep){ .kind = ESTEP_RETURN, .stmt = s });
    return f;
}

/* Run statements in order until one breaks out, continues or fails. */
static Flow exec_body(Eval *ev, StmtList body)
{
    for (int i = 0; i < body.n; i++) {
        Flow f = exec_stmt(ev, body.items[i]);
        if (f != FLOW_NEXT)
            return f;
    }
    return FLOW_NEXT;
}

bool eval_module(Eval *ev, const Module *m)
{
    return exec_body(ev, m->body) != FLOW_ERROR;
}

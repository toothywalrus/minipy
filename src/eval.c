/* The tree-walking evaluator: see eval.h.
 *
 * exec_stmt() runs one statement and eval() computes one expression. Each
 * is a switch on the node's kind that calls itself on the node's children,
 * so the C call stack follows the shape of the tree.
 *
 * Every Object * that eval() returns is a new reference: the caller owns
 * it and must decref() it, or hand it on to something that will, such as
 * a variable. Each error path below gives back what it holds.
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

static void step(Eval *ev, EStep s)
{
    if (ev->hook)
        ev->hook(ev->hook_ctx, ev, &s);
}

/* At the end, as at the end of a CPython program, the variables let go of
   their values; objects nothing else refers to are freed. */
void eval_free(Eval *ev)
{
    for (int i = 0; i < ev->nvars; i++) {
        Object *v = ev->vars[i].value;
        ev->vars[i].value = NULL;
        decref(v);
        step(ev, (EStep){ .kind = ESTEP_STORE, .name = ev->vars[i].name, .old = v });
    }
    free(ev->vars);
    ev->vars = NULL;
    ev->nvars = ev->cap = 0;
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

/* The functions a program can call. They are not objects yet, so a call
   names one directly, and the name alone is not a value. */
static bool is_call_to(const Expr *e, const char *name)
{
    return e->kind == Call_kind && e->v.Call.func->kind == Name_kind &&
           strcmp(e->v.Call.func->v.Name.id, name) == 0;
}

static bool check_expr(Eval *ev, const Expr *e);

static bool check_list(Eval *ev, ExprList l)
{
    for (int i = 0; i < l.n; i++)
        if (!check_expr(ev, l.items[i]))
            return false;
    return true;
}

static bool check_expr(Eval *ev, const Expr *e)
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
        return check_expr(ev, e->v.BinOp.left) && check_expr(ev, e->v.BinOp.right);
    case UnaryOp_kind:
        return check_expr(ev, e->v.UnaryOp.operand);
    case IfExp_kind:
        return check_expr(ev, e->v.IfExp.test) && check_expr(ev, e->v.IfExp.body) &&
               check_expr(ev, e->v.IfExp.orelse);
    case Compare_kind:
        for (int i = 0; i < e->v.Compare.ops.n; i++) {
            CmpOperator op = e->v.Compare.ops.items[i];
            if (op == In || op == NotIn)
                return fail(ev, e->pos, "'%s' is not supported yet", op == In ? "in" : "not in");
        }
        return check_expr(ev, e->v.Compare.left) && check_list(ev, e->v.Compare.comparators);
    case Constant_kind:
        switch (e->v.Constant.kind) {
        case CONST_INT:
            if (!literal_value(e, &v))
                return fail(ev, e->pos, "this int does not fit in 64 bits");
            return true;
        case CONST_TRUE: case CONST_FALSE: case CONST_NONE:
            return true;
        case CONST_FLOAT: return fail(ev, e->pos, "floats are not supported yet");
        case CONST_STR: return fail(ev, e->pos, "strings are not supported yet");
        case CONST_ELLIPSIS: return fail(ev, e->pos, "'...' is not supported yet");
        }
        return true;
    case Name_kind:
        if (strcmp(e->v.Name.id, "print") == 0)
            return fail(ev, e->pos, "functions are not objects yet: print can only be called");
        return true;
    case Call_kind:
        if (e->v.Call.keywords.n)
            return fail(ev, e->pos, "keyword arguments are not supported yet");
        if (is_call_to(e, "type") && e->v.Call.args.n != 1)
            return fail(ev, e->pos, "type() takes one argument here");
        if (!is_call_to(e, "print") && !is_call_to(e, "type"))
            return fail(ev, e->pos, "calls are not supported yet, except print() and type()");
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

/* A call names print or type directly, so a variable of that name would
   not change what the call does, as it would in Python. */
static bool check_target(Eval *ev, const Expr *t)
{
    if (t->kind != Name_kind)
        return fail(ev, t->pos, "only names can be assigned to yet");
    if (strcmp(t->v.Name.id, "print") == 0 || strcmp(t->v.Name.id, "type") == 0)
        return fail(ev, t->pos, "assigning to '%s' is not supported yet", t->v.Name.id);
    return true;
}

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
            if (!check_target(ev, s->v.Assign.targets.items[i]))
                return false;
        return check_expr(ev, s->v.Assign.value);
    case AugAssign_kind:
        if (!check_target(ev, s->v.AugAssign.target))
            return false;
        if (s->v.AugAssign.op == Div)
            return fail(ev, s->pos, "'/=' is not supported yet: it makes a float");
        if (s->v.AugAssign.op == MatMult)
            return fail(ev, s->pos, "'@=' is not supported");
        return check_expr(ev, s->v.AugAssign.value);
    case While_kind:
        return check_expr(ev, s->v.While.test) &&
               check_body(ev, s->v.While.body, loops + 1) &&
               check_body(ev, s->v.While.orelse, loops);
    case If_kind:
        return check_expr(ev, s->v.If.test) && check_body(ev, s->v.If.body, loops) &&
               check_body(ev, s->v.If.orelse, loops);
    case Expr_kind:
        return check_expr(ev, s->v.Expr.value);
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

/* Bind name to value. The variable takes over the caller's reference, and
   gives back the one it held before. */
static void store(Eval *ev, const char *name, Object *value)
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
        v->value = NULL;
    }
    Object *old = v->value;
    v->value = value;
    if (old)
        decref(old);
    step(ev, (EStep){ .kind = ESTEP_STORE, .name = name, .value = value, .old = old });
}

/* The names a program can use without assigning them: the types. */
static Object *builtin(const char *name)
{
    if (strcmp(name, "int") == 0)
        return &Int_Type.base;
    if (strcmp(name, "bool") == 0)
        return &Bool_Type.base;
    if (strcmp(name, "type") == 0)
        return &Type_Type.base;
    return NULL;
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

static bool int_binop(Eval *ev, Pos pos, Operator op, int64_t a, int64_t b, int64_t *out)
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


/* An operator applied to two objects. At this lesson the evaluator itself
   knows which types an operator works on: ints, and bools, which are ints. */
static Object *binop(Eval *ev, Pos pos, Operator op, bool inplace, Object *a, Object *b)
{
    if (!is_int(a) || !is_int(b)) {
        fail(ev, pos, "TypeError: unsupported operand type(s) for %s%s: '%s' and '%s'",
             operator_symbol(op), inplace ? "=" : "", a->type->name, b->type->name);
        return NULL;
    }
    int64_t r;
    if (!int_binop(ev, pos, op, int_value(a), int_value(b), &r))
        return NULL;
    return int_new(r);
}

static const char *cmp_symbol(CmpOperator op)
{
    static const char *const s[] = { "==", "!=", "<", "<=", ">", ">=", "is", "is not",
                                     "in", "not in" };
    return s[op];
}

/* One comparison, into *result. is and is not compare the pointers. */
static bool compare(Eval *ev, Pos pos, CmpOperator op, Object *a, Object *b, bool *result)
{
    if (op == Is || op == IsNot) {
        *result = (a == b) == (op == Is);
        return true;
    }
    if (is_int(a) && is_int(b)) {
        int64_t x = int_value(a), y = int_value(b);
        switch (op) {
        case Eq: *result = x == y; return true;
        case NotEq: *result = x != y; return true;
        case Lt: *result = x < y; return true;
        case LtE: *result = x <= y; return true;
        case Gt: *result = x > y; return true;
        case GtE: *result = x >= y; return true;
        default: break;
        }
    }
    /* Objects of other types are equal only to themselves, and have no
       order. */
    if (op == Eq || op == NotEq) {
        *result = (a == b) == (op == Eq);
        return true;
    }
    return fail(ev, pos, "TypeError: '%s' not supported between instances of '%s' and '%s'",
                cmp_symbol(op), a->type->name, b->type->name);
}

/* Python's truth: None and 0 are false, other ints and types true. */
static bool is_true(Object *o)
{
    if (o == None)
        return false;
    if (is_int(o))
        return int_value(o) != 0;
    return true;
}

/* --------------------------------------------------------- expressions */

static Object *eval(Eval *ev, const Expr *e);

/* print(a, b): every argument is evaluated first, then their reprs are
   written, separated by spaces. Returns None, like Python's. */
static Object *print(Eval *ev, const Expr *call)
{
    ExprList args = call->v.Call.args;
    Object **values = malloc(sizeof *values * (size_t)(args.n ? args.n : 1));
    if (!values) {
        perror("minipy");
        exit(2);
    }
    for (int i = 0; i < args.n; i++) {
        values[i] = eval(ev, args.items[i]);
        if (!values[i]) {
            while (i-- > 0)
                decref(values[i]);
            free(values);
            return NULL;
        }
    }
    char line[256], one[64];
    int n = 0;
    line[0] = '\0';
    for (int i = 0; i < args.n; i++) {
        object_repr(values[i], one, sizeof one);
        if (ev->out)
            fprintf(ev->out, "%s%s", i ? " " : "", one);
        if (n < (int)sizeof line)       /* the trace's copy may be cut short */
            n += snprintf(line + n, sizeof line - (size_t)n, "%s%s", i ? " " : "", one);
        decref(values[i]);
    }
    if (ev->out)
        fputc('\n', ev->out);
    free(values);
    step(ev, (EStep){ .kind = ESTEP_PRINT, .expr = call, .text = line });
    return incref(None);
}

static Object *eval_inner(Eval *ev, const Expr *e)
{
    Object *a, *b, *r;
    int64_t v;
    switch (e->kind) {
    case Constant_kind:
        switch (e->v.Constant.kind) {
        case CONST_TRUE: return incref(True);
        case CONST_FALSE: return incref(False);
        case CONST_NONE: return incref(None);
        default:
            /* A new int object each time: see "Where minipy differs". */
            literal_value(e, &v);
            return int_new(v);
        }
    case Name_kind: {
        Var *var = lookup(ev, e->v.Name.id);
        if (var)
            return incref(var->value);
        Object *t = builtin(e->v.Name.id);
        if (t)
            return incref(t);
        fail(ev, e->pos, "NameError: name '%s' is not defined", e->v.Name.id);
        return NULL;
    }
    case BinOp_kind:
        a = eval(ev, e->v.BinOp.left);
        if (!a)
            return NULL;
        b = eval(ev, e->v.BinOp.right);
        if (!b) {
            decref(a);
            return NULL;
        }
        r = binop(ev, e->pos, e->v.BinOp.op, false, a, b);
        decref(a);
        decref(b);
        return r;
    case UnaryOp_kind:
        a = eval(ev, e->v.UnaryOp.operand);
        if (!a)
            return NULL;
        if (e->v.UnaryOp.op == Not) {
            r = bool_from(!is_true(a));
        } else if (!is_int(a)) {
            fail(ev, e->pos, "TypeError: bad operand type for unary %s: '%s'",
                 e->v.UnaryOp.op == USub ? "-" : e->v.UnaryOp.op == UAdd ? "+" : "~",
                 a->type->name);
            r = NULL;
        } else if (e->v.UnaryOp.op == USub && int_value(a) == INT64_MIN) {
            overflow(ev, e->pos);
            r = NULL;
        } else {
            v = int_value(a);
            r = int_new(e->v.UnaryOp.op == USub ? -v : e->v.UnaryOp.op == UAdd ? v : ~v);
        }
        decref(a);
        return r;
    case BoolOp_kind:
        /* and: the first false operand, or the last; or: the first true
           one, or the last. The ones passed over are given back. */
        for (int i = 0; i < e->v.BoolOp.values.n; i++) {
            r = eval(ev, e->v.BoolOp.values.items[i]);
            if (!r || i == e->v.BoolOp.values.n - 1 ||
                (e->v.BoolOp.op == And) != is_true(r))
                return r;
            decref(r);
        }
        return NULL;
    case Compare_kind: {
        /* a < b < c is a < b and b < c, with b evaluated once. */
        bool result = true;
        a = eval(ev, e->v.Compare.left);
        if (!a)
            return NULL;
        for (int i = 0; i < e->v.Compare.ops.n && result; i++) {
            b = eval(ev, e->v.Compare.comparators.items[i]);
            if (!b || !compare(ev, e->pos, e->v.Compare.ops.items[i], a, b, &result)) {
                decref(a);
                if (b)
                    decref(b);
                return NULL;
            }
            decref(a);
            a = b;
        }
        decref(a);
        return bool_from(result);
    }
    case IfExp_kind:
        a = eval(ev, e->v.IfExp.test);
        if (!a)
            return NULL;
        bool t = is_true(a);
        decref(a);
        return eval(ev, t ? e->v.IfExp.body : e->v.IfExp.orelse);
    case Call_kind:
        if (is_call_to(e, "print"))
            return print(ev, e);
        /* type(x): the type of x, which is an object like any other. */
        a = eval(ev, e->v.Call.args.items[0]);
        if (!a)
            return NULL;
        r = incref(&a->type->base);
        decref(a);
        return r;
    default:
        /* Displays, attributes...: refused by eval_check(). */
        fail(ev, e->pos, "cannot evaluate %s", expr_kind_name(e->kind));
        return NULL;
    }
}

static Object *eval(Eval *ev, const Expr *e)
{
    step(ev, (EStep){ .kind = ESTEP_CALL, .expr = e });
    Object *r = eval_inner(ev, e);
    if (r)
        step(ev, (EStep){ .kind = ESTEP_VALUE, .expr = e, .value = r });
    step(ev, (EStep){ .kind = ESTEP_RETURN, .expr = e });
    return r;
}

/* ---------------------------------------------------------- statements */

typedef enum { FLOW_NEXT, FLOW_BREAK, FLOW_CONTINUE, FLOW_ERROR } Flow;

static Flow exec_body(Eval *ev, StmtList body);

/* Evaluate a test and give the value back: only its truth is needed. */
static bool test(Eval *ev, const Expr *e, bool *out)
{
    Object *v = eval(ev, e);
    if (!v)
        return false;
    *out = is_true(v);
    decref(v);
    return true;
}

static Flow exec_inner(Eval *ev, const Stmt *s)
{
    Object *v, *old, *r;
    bool t;
    switch (s->kind) {
    case Expr_kind:
        v = eval(ev, s->v.Expr.value);
        if (!v)
            return FLOW_ERROR;
        decref(v);              /* the value of an expression statement */
        return FLOW_NEXT;
    case Assign_kind:
        /* a = b = value: evaluate once, store left to right, one
           reference for each name. The last name takes the reference
           eval() returned. */
        v = eval(ev, s->v.Assign.value);
        if (!v)
            return FLOW_ERROR;
        for (int i = 0; i < s->v.Assign.targets.n; i++) {
            bool last = i == s->v.Assign.targets.n - 1;
            store(ev, s->v.Assign.targets.items[i]->v.Name.id, last ? v : incref(v));
        }
        return FLOW_NEXT;
    case AugAssign_kind: {
        const Expr *target = s->v.AugAssign.target;
        old = eval(ev, target);
        if (!old)
            return FLOW_ERROR;
        v = eval(ev, s->v.AugAssign.value);
        if (!v) {
            decref(old);
            return FLOW_ERROR;
        }
        r = binop(ev, s->pos, s->v.AugAssign.op, true, old, v);
        decref(old);
        decref(v);
        if (!r)
            return FLOW_ERROR;
        store(ev, target->v.Name.id, r);
        return FLOW_NEXT;
    }
    case If_kind:
        if (!test(ev, s->v.If.test, &t))
            return FLOW_ERROR;
        step(ev, (EStep){ .kind = ESTEP_BRANCH, .stmt = s, .value = t ? True : False });
        return exec_body(ev, t ? s->v.If.body : s->v.If.orelse);
    case While_kind:
        for (;;) {
            if (!test(ev, s->v.While.test, &t))
                return FLOW_ERROR;
            step(ev, (EStep){ .kind = ESTEP_BRANCH, .stmt = s, .value = t ? True : False });
            if (!t)     /* the loop ended without break: run the else part */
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

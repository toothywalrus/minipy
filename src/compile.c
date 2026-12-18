#include <stdlib.h>
#include <string.h>

#include "compile.h"
#include "opcode.h"

/* A loop being compiled: where continue and break go. */
typedef struct Loop {
    int start, end;             /* labels */
    struct Loop *outer;
} Loop;

typedef struct {
    Code *code;
    InstrSeq seq;
    Loop *loop;
    const bool *imported;       /* gc, sys */
    CompileHook hook;
    void *hook_ctx;
    const Expr *expr;
    const Stmt *stmt;
} Compiler;

/* A display longer than this is built up item by item, so that the stack
   stays small: _PY_STACK_USE_GUIDELINE in CPython. */
#define STACK_USE_GUIDELINE 30

static void hook(Compiler *c, int label)
{
    if (c->hook)
        c->hook(c->hook_ctx, c->code,
                &(CompileStep){ .expr = c->expr, .stmt = c->stmt, .seq = &c->seq, .label = label });
}

static void emit(Compiler *c, int op, int arg, Pos pos)
{
    seq_emit(&c->seq, op, arg, pos);
    hook(c, -1);
}

static void use_label(Compiler *c, int label)
{
    seq_use_label(&c->seq, label);
    hook(c, label);
}

static int new_label(Compiler *c)
{
    return seq_new_label(&c->seq);
}

/* --------------------------------------------------------- expressions */

static void expr(Compiler *c, const Expr *e);

static Object *constant_object(const Expr *e)
{
    switch (e->v.Constant.kind) {
    case CONST_TRUE: return incref(True);
    case CONST_FALSE: return incref(False);
    case CONST_FLOAT: return float_new(e->v.Constant.f);
    case CONST_INT: return int_from_decimal(e->v.Constant.s, e->v.Constant.len);
    case CONST_STR:
        /* A constant that looks like a name is interned, as CPython's
           intern_constants() does it. */
        return str_is_identifier_like(e->v.Constant.s, e->v.Constant.len)
                   ? str_intern_utf8(e->v.Constant.s, e->v.Constant.len, false)
                   : str_from_utf8(e->v.Constant.s, e->v.Constant.len);
    default: return incref(None);
    }
}

static void name(Compiler *c, const Expr *e, int op)
{
    emit(c, op, code_name(c->code, e->v.Name.id), e->pos);
}

/* BINARY_OP's argument: CPython lists the operators by name. */
static int binary_op_arg(Operator op, bool inplace)
{
    static const int number[] = { [Add] = 0, [BitAnd] = 1, [FloorDiv] = 2, [LShift] = 3,
                                  [MatMult] = 4, [Mult] = 5, [Mod] = 6, [BitOr] = 7,
                                  [Pow] = 8, [RShift] = 9, [Sub] = 10, [Div] = 11,
                                  [BitXor] = 12 };
    return number[op] + (inplace ? BINARY_OPS : 0);
}

static void compare_op(Compiler *c, CmpOperator op, Pos pos)
{
    static const CmpOp cmp[] = { [Eq] = CMP_EQ, [NotEq] = CMP_NE, [Lt] = CMP_LT,
                                 [LtE] = CMP_LE, [Gt] = CMP_GT, [GtE] = CMP_GE };
    switch (op) {
    case Is: case IsNot: emit(c, IS_OP, op == IsNot, pos); break;
    case In: case NotIn: emit(c, CONTAINS_OP, op == NotIn, pos); break;
    default: emit(c, COMPARE_OP, compare_arg(cmp[op]), pos);
    }
}

/* a < b < c: b is wanted twice, so it is copied under the pair that is
   compared. If a < b is false it is the answer, and b has to go. */
static void compare(Compiler *c, const Expr *e)
{
    int n = e->v.Compare.ops.n;
    expr(c, e->v.Compare.left);
    if (n == 1) {
        expr(c, e->v.Compare.comparators.items[0]);
        compare_op(c, e->v.Compare.ops.items[0], e->pos);
        return;
    }
    int cleanup = new_label(c), end = new_label(c);
    for (int i = 0; i < n - 1; i++) {
        expr(c, e->v.Compare.comparators.items[i]);
        emit(c, SWAP, 2, e->pos);
        emit(c, COPY, 2, e->pos);
        compare_op(c, e->v.Compare.ops.items[i], e->pos);
        emit(c, COPY, 1, e->pos);
        emit(c, TO_BOOL, 0, e->pos);
        emit(c, POP_JUMP_IF_FALSE, cleanup, e->pos);
        emit(c, POP_TOP, 0, e->pos);
    }
    expr(c, e->v.Compare.comparators.items[n - 1]);
    compare_op(c, e->v.Compare.ops.items[n - 1], e->pos);
    emit(c, JUMP_NO_INTERRUPT, end, NO_LOCATION);
    use_label(c, cleanup);
    emit(c, SWAP, 2, e->pos);
    emit(c, POP_TOP, 0, e->pos);
    use_label(c, end);
}

/* Jump to target if e is true (cond) or false (!cond), and go on to the
   next instruction otherwise. Nothing stays on the stack. Tests are
   compiled this way instead of as values: `not`, `and`, `or` and chains
   become jumps, with no bool in between. */
static void jump_if(Compiler *c, Pos pos, const Expr *e, int target, bool cond)
{
    if (e->kind == UnaryOp_kind && e->v.UnaryOp.op == Not) {
        jump_if(c, pos, e->v.UnaryOp.operand, target, !cond);
        return;
    }
    if (e->kind == BoolOp_kind) {
        /* `and` is decided by its first false value, `or` by its first true
           one. If that is the outcome to jump on, those jumps go to the
           target, otherwise past the end. */
        bool decides = e->v.BoolOp.op == Or;
        int to = decides == cond ? target : new_label(c);
        int last = e->v.BoolOp.values.n - 1;
        for (int i = 0; i < last; i++)
            jump_if(c, pos, e->v.BoolOp.values.items[i], to, decides);
        jump_if(c, pos, e->v.BoolOp.values.items[last], target, cond);
        if (to != target)
            use_label(c, to);
        return;
    }
    if (e->kind == IfExp_kind) {
        int end = new_label(c), orelse = new_label(c);
        jump_if(c, pos, e->v.IfExp.test, orelse, false);
        jump_if(c, pos, e->v.IfExp.body, target, cond);
        emit(c, JUMP_NO_INTERRUPT, end, NO_LOCATION);
        use_label(c, orelse);
        jump_if(c, pos, e->v.IfExp.orelse, target, cond);
        use_label(c, end);
        return;
    }
    if (e->kind == Compare_kind && e->v.Compare.ops.n > 1) {
        int n = e->v.Compare.ops.n, cleanup = new_label(c), end = new_label(c);
        expr(c, e->v.Compare.left);
        for (int i = 0; i < n - 1; i++) {
            expr(c, e->v.Compare.comparators.items[i]);
            emit(c, SWAP, 2, e->pos);
            emit(c, COPY, 2, e->pos);
            compare_op(c, e->v.Compare.ops.items[i], e->pos);
            emit(c, TO_BOOL, 0, e->pos);
            emit(c, POP_JUMP_IF_FALSE, cleanup, e->pos);
        }
        expr(c, e->v.Compare.comparators.items[n - 1]);
        compare_op(c, e->v.Compare.ops.items[n - 1], e->pos);
        emit(c, TO_BOOL, 0, e->pos);
        emit(c, cond ? POP_JUMP_IF_TRUE : POP_JUMP_IF_FALSE, target, e->pos);
        emit(c, JUMP_NO_INTERRUPT, end, NO_LOCATION);
        use_label(c, cleanup);
        emit(c, POP_TOP, 0, e->pos);
        if (!cond)
            emit(c, JUMP_NO_INTERRUPT, target, NO_LOCATION);
        use_label(c, end);
        return;
    }
    expr(c, e);
    emit(c, TO_BOOL, 0, e->pos);
    emit(c, cond ? POP_JUMP_IF_TRUE : POP_JUMP_IF_FALSE, target, e->pos);
}

/* [a, b] and (a, b). */
static void display(Compiler *c, const Expr *e)
{
    bool tuple = e->kind == Tuple_kind;
    ExprList elts = tuple ? e->v.Tuple.elts : e->v.List.elts;
    bool big = elts.n > STACK_USE_GUIDELINE;
    if (big)
        emit(c, BUILD_LIST, 0, e->pos);
    for (int i = 0; i < elts.n; i++) {
        expr(c, elts.items[i]);
        if (big)
            emit(c, LIST_APPEND, 1, e->pos);
    }
    if (!big)
        emit(c, tuple ? BUILD_TUPLE : BUILD_LIST, elts.n, e->pos);
    else if (tuple)
        emit(c, CALL_INTRINSIC_1, INTRINSIC_LIST_TO_TUPLE, e->pos);
}

/* Pairs first to end of {k: v, ...}. */
static void dict_part(Compiler *c, const Expr *e, int first, int end)
{
    bool big = (end - first) * 2 > STACK_USE_GUIDELINE;
    if (big)
        emit(c, BUILD_MAP, 0, e->pos);
    for (int i = first; i < end; i++) {
        expr(c, e->v.Dict.keys.items[i]);
        expr(c, e->v.Dict.values.items[i]);
        if (big)
            emit(c, MAP_ADD, 1, e->pos);
    }
    if (!big)
        emit(c, BUILD_MAP, end - first, e->pos);
}

static void dict_display(Compiler *c, const Expr *e)
{
    int n = e->v.Dict.keys.n, waiting = 0;
    bool have_dict = false;
    for (int i = 0; i < n; i++) {
        if (waiting * 2 > STACK_USE_GUIDELINE) {
            dict_part(c, e, i - waiting, i + 1);
            if (have_dict)
                emit(c, DICT_UPDATE, 1, e->pos);
            have_dict = true;
            waiting = 0;
        } else {
            waiting++;
        }
    }
    if (waiting) {
        dict_part(c, e, n - waiting, n);
        if (have_dict)
            emit(c, DICT_UPDATE, 1, e->pos);
    } else if (!have_dict) {
        emit(c, BUILD_MAP, 0, e->pos);
    }
}

/* A method's instructions belong to the line its name is on, which in a
   call chain over several lines is not the line the call starts on. */
static Pos attribute_pos(Pos pos, const Expr *attr)
{
    if (pos.lineno != attr->pos.end_lineno) {
        int len = (int)strlen(attr->v.Attribute.attr);
        pos.lineno = attr->pos.end_lineno;
        pos.col_offset = attr->pos.end_col_offset - len;
        if (pos.end_lineno < pos.lineno)
            pos.end_lineno = pos.lineno;
        if (pos.lineno == pos.end_lineno && pos.end_col_offset < pos.col_offset)
            pos.end_col_offset = pos.col_offset;
    }
    return pos;
}

/* Whether e is the name of a module the program imports. */
static bool is_imported(const Compiler *c, const Expr *e)
{
    return e->kind == Name_kind && ((c->imported[0] && strcmp(e->v.Name.id, "gc") == 0) ||
                                    (c->imported[1] && strcmp(e->v.Name.id, "sys") == 0));
}

static void call(Compiler *c, const Expr *e)
{
    const Expr *func = e->v.Call.func;
    ExprList args = e->v.Call.args;
    Pos pos = e->pos;
    if (func->kind == Attribute_kind) {
        bool method = !is_imported(c, func->v.Attribute.value) && args.n < STACK_USE_GUIDELINE;
        expr(c, func->v.Attribute.value);
        emit(c, LOAD_ATTR, code_name(c->code, func->v.Attribute.attr) << 1 | method,
             attribute_pos(func->pos, func));
        if (method)
            pos = attribute_pos(e->pos, func);
        else
            emit(c, PUSH_NULL, 0, func->pos);
    } else {
        expr(c, func);
        emit(c, PUSH_NULL, 0, func->pos);
    }
    for (int i = 0; i < args.n; i++)
        expr(c, args.items[i]);
    emit(c, CALL, args.n, pos);
}

/* Compile e: afterwards its value is on the stack, one deeper than
   before. */
static void expr(Compiler *c, const Expr *e)
{
    const Expr *outer = c->expr;
    c->expr = e;
    switch (e->kind) {
    case Constant_kind:
        emit(c, LOAD_CONST, code_const(c->code, constant_object(e)), e->pos);
        break;
    case Name_kind:
        name(c, e, LOAD_NAME);
        break;
    case BinOp_kind:
        expr(c, e->v.BinOp.left);
        expr(c, e->v.BinOp.right);
        emit(c, BINARY_OP, binary_op_arg(e->v.BinOp.op, false), e->pos);
        break;
    case UnaryOp_kind:
        expr(c, e->v.UnaryOp.operand);
        switch (e->v.UnaryOp.op) {
        case USub: emit(c, UNARY_NEGATIVE, 0, e->pos); break;
        case Invert: emit(c, UNARY_INVERT, 0, e->pos); break;
        case UAdd: emit(c, CALL_INTRINSIC_1, INTRINSIC_UNARY_POSITIVE, e->pos); break;
        case Not:
            emit(c, TO_BOOL, 0, e->pos);
            emit(c, UNARY_NOT, 0, e->pos);
            break;
        }
        break;
    case BoolOp_kind: {
        /* The value that decides is the answer, so the jump keeps it. */
        ExprList values = e->v.BoolOp.values;
        int end = new_label(c);
        for (int i = 0; i < values.n - 1; i++) {
            expr(c, values.items[i]);
            emit(c, e->v.BoolOp.op == And ? JUMP_IF_FALSE : JUMP_IF_TRUE, end, e->pos);
            emit(c, POP_TOP, 0, e->pos);
        }
        expr(c, values.items[values.n - 1]);
        use_label(c, end);
        break;
    }
    case Compare_kind:
        compare(c, e);
        break;
    case IfExp_kind: {
        int end = new_label(c), orelse = new_label(c);
        jump_if(c, e->pos, e->v.IfExp.test, orelse, false);
        expr(c, e->v.IfExp.body);
        emit(c, JUMP_NO_INTERRUPT, end, NO_LOCATION);
        use_label(c, orelse);
        expr(c, e->v.IfExp.orelse);
        use_label(c, end);
        break;
    }
    case Call_kind:
        call(c, e);
        break;
    case List_kind:
    case Tuple_kind:
        display(c, e);
        break;
    case Dict_kind:
        dict_display(c, e);
        break;
    case Subscript_kind:
        expr(c, e->v.Subscript.value);
        expr(c, e->v.Subscript.slice);
        emit(c, BINARY_OP, BINARY_SUBSCR, e->pos);
        break;
    case Set_kind: case Attribute_kind: case Slice_kind:
        break;                  /* refused by eval_check() */
    }
    c->expr = outer;
}

/* ---------------------------------------------------------- statements */

static void body(Compiler *c, StmtList list);

/* Store the value on top of the stack in t. */
static void store(Compiler *c, const Expr *t)
{
    if (t->kind == Name_kind) {
        name(c, t, STORE_NAME);
    } else {
        expr(c, t->v.Subscript.value);
        expr(c, t->v.Subscript.slice);
        emit(c, STORE_SUBSCR, 0, t->pos);
    }
}

static void delete(Compiler *c, const Expr *t)
{
    if (t->kind == Name_kind) {
        name(c, t, DELETE_NAME);
    } else if (t->kind == Subscript_kind) {
        expr(c, t->v.Subscript.value);
        expr(c, t->v.Subscript.slice);
        emit(c, DELETE_SUBSCR, 0, t->pos);
    } else {
        ExprList l = t->kind == Tuple_kind ? t->v.Tuple.elts : t->v.List.elts;
        for (int i = 0; i < l.n; i++)
            delete(c, l.items[i]);
    }
}

static void aug_assign(Compiler *c, const Stmt *s)
{
    const Expr *t = s->v.AugAssign.target;
    int op = binary_op_arg(s->v.AugAssign.op, true);
    if (t->kind == Name_kind) {
        name(c, t, LOAD_NAME);
        expr(c, s->v.AugAssign.value);
        emit(c, BINARY_OP, op, s->pos);
        name(c, t, STORE_NAME);
        return;
    }
    /* a[k] += v: a and k are evaluated once and used twice. */
    expr(c, t->v.Subscript.value);
    expr(c, t->v.Subscript.slice);
    emit(c, COPY, 2, t->pos);
    emit(c, COPY, 2, t->pos);
    emit(c, BINARY_OP, BINARY_SUBSCR, t->pos);      /* a, k, a[k] */
    expr(c, s->v.AugAssign.value);
    emit(c, BINARY_OP, op, s->pos);                 /* a, k, result */
    emit(c, SWAP, 3, t->pos);
    emit(c, SWAP, 2, t->pos);                       /* result, a, k */
    emit(c, STORE_SUBSCR, 0, t->pos);
}

static void stmt(Compiler *c, const Stmt *s)
{
    const Stmt *outer = c->stmt;
    c->stmt = s;
    switch (s->kind) {
    case Expr_kind:
        if (s->v.Expr.value->kind == Constant_kind) {
            emit(c, NOP, 0, s->pos);        /* a value with no effect */
            break;
        }
        expr(c, s->v.Expr.value);
        emit(c, POP_TOP, 0, NO_LOCATION);
        break;
    case Assign_kind:
        expr(c, s->v.Assign.value);
        for (int i = 0; i < s->v.Assign.targets.n; i++) {
            if (i < s->v.Assign.targets.n - 1)
                emit(c, COPY, 1, s->pos);
            store(c, s->v.Assign.targets.items[i]);
        }
        break;
    case AugAssign_kind:
        aug_assign(c, s);
        break;
    case Delete_kind:
        for (int i = 0; i < s->v.Delete.targets.n; i++)
            delete(c, s->v.Delete.targets.items[i]);
        break;
    case If_kind: {
        int end = new_label(c), orelse = s->v.If.orelse.n ? new_label(c) : end;
        jump_if(c, s->pos, s->v.If.test, orelse, false);
        body(c, s->v.If.body);
        if (s->v.If.orelse.n) {
            emit(c, JUMP_NO_INTERRUPT, end, NO_LOCATION);
            use_label(c, orelse);
            body(c, s->v.If.orelse);
        }
        use_label(c, end);
        break;
    }
    case While_kind: {
        int start = new_label(c), end = new_label(c), anchor = new_label(c);
        Loop loop = { start, end, c->loop };
        use_label(c, start);
        c->loop = &loop;
        jump_if(c, s->pos, s->v.While.test, anchor, false);
        body(c, s->v.While.body);
        emit(c, JUMP, start, NO_LOCATION);
        c->loop = loop.outer;
        use_label(c, anchor);
        body(c, s->v.While.orelse);     /* break jumps past it */
        use_label(c, end);
        break;
    }
    case Break_kind:
    case Continue_kind:
        emit(c, NOP, 0, s->pos);
        emit(c, JUMP, s->kind == Break_kind ? c->loop->end : c->loop->start, s->pos);
        break;
    case Pass_kind:
        emit(c, NOP, 0, s->pos);
        break;
    case Import_kind:
        for (int i = 0; i < s->v.Import.names.n; i++) {
            const Alias *a = s->v.Import.names.items[i];
            /* The level and the from list, which import a has none of. */
            emit(c, LOAD_CONST, code_const(c->code, int_new(0)), s->pos);
            emit(c, LOAD_CONST, code_const(c->code, incref(None)), s->pos);
            emit(c, IMPORT_NAME, code_name(c->code, a->name) << 2, s->pos);
            emit(c, STORE_NAME, code_name(c->code, a->name), s->pos);
        }
        break;
    case FunctionDef_kind:
    case Return_kind:
        break;                  /* refused by eval_check() */
    }
    c->stmt = outer;
}

static void body(Compiler *c, StmtList list)
{
    for (int i = 0; i < list.n; i++)
        stmt(c, list.items[i]);
}

/* --codegen: the list, with each jump's label replaced by the index of the
   instruction it marks. */
static void print_list(FILE *out, const InstrSeq *s)
{
    for (int i = 0; i < s->n; i++) {
        const Instr *ins = &s->items[i];
        ArgKind kind = opcode_arg(ins->op);
        int arg = kind == ARG_NONE ? -1 : kind == ARG_JUMP ? s->labels[ins->arg] : ins->arg;
        fprintf(out, "%d %d %d %d %d %d\n", ins->op, arg, ins->pos.lineno, ins->pos.end_lineno,
                ins->pos.col_offset, ins->pos.end_col_offset);
    }
}

void compile_module(Code *code, const Module *m, const bool imported[2], FILE *out,
                    CompileHook hook, void *hook_ctx)
{
    Compiler c = { .code = code, .imported = imported, .hook = hook, .hook_ctx = hook_ctx };
    seq_emit(&c.seq, RESUME, 0, (Pos){ 0, 0, 1, 0 });
    body(&c, m->body);
    emit(&c, LOAD_CONST, code_const(code, incref(None)), NO_LOCATION);
    emit(&c, RETURN_VALUE, 0, NO_LOCATION);
    if (out)
        print_list(out, &c.seq);
    const char *error;
    int line;
    if (!assemble(code, &c.seq, &error, &line)) {
        /* The compiler itself is wrong: no program should get here. */
        fprintf(stderr, "minipy: compiled code is invalid at line %d: %s\n", line, error);
        abort();
    }
    seq_free(&c.seq);
}

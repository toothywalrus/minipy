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
#include "gc.h"

/* The interpreter's own objects, the globals dict and the names' strs,
   are made before the program runs and freed after it, between these two
   calls: like the static types, they are left out of the counts that
   --refs prints, and out of the tracers' hooks, which describe the
   program's own objects. */
typedef struct {
    int64_t created, freed;
    bool quiet;
    void (*object)(Object *, bool);
    void (*str)(const StrStep *);
    void (*dict)(const DictStep *);
} Quiet;

static Quiet quiet_begin(void)
{
    Quiet q = { objects_created, objects_freed, objects_quiet, object_hook, str_hook, dict_hook };
    objects_quiet = true;
    object_hook = NULL;
    str_hook = NULL;
    dict_hook = NULL;
    return q;
}

static void quiet_end(Quiet q)
{
    objects_created = q.created;
    objects_freed = q.freed;
    objects_quiet = q.quiet;
    object_hook = q.object;
    str_hook = q.str;
    dict_hook = q.dict;
}

/* The globals dict's own work, finding a name's slot and hashing its key,
   is not the program's: --trace-dict and --trace-str leave it out, unless
   ev->trace_globals asks for the dict's steps (--trace-names). */
typedef struct {
    void (*str)(const StrStep *);
    void (*dict)(const DictStep *);
} Hooks;

/* The value a name has now, borrowed, or NULL, read without any hook: the
   tracers want the old value of a variable that is stored or deleted, but
   CPython's STORE_NAME and DELETE_NAME make one search, not two. */
static Object *peek(const Eval *ev, Object *key)
{
    Hooks h = { str_hook, dict_hook };
    str_hook = NULL;
    dict_hook = NULL;
    Object *v = NULL;
    if (dict_getitem_ref(ev->globals, key, &v) == 1)
        decref(v);              /* the dict still holds it */
    str_hook = h.str;
    dict_hook = h.dict;
    return v;
}

static Hooks globals_begin(const Eval *ev)
{
    Hooks h = { str_hook, dict_hook };
    str_hook = NULL;
    if (!ev->trace_globals)
        dict_hook = NULL;
    return h;
}

static void globals_end(Hooks h)
{
    str_hook = h.str;
    dict_hook = h.dict;
}

void eval_init(Eval *ev, FILE *out)
{
    memset(ev, 0, sizeof *ev);
    ev->out = out;
    objects_init();
    Quiet q = quiet_begin();
    ev->globals = dict_new();
    quiet_end(q);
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
    ev->ending = true;
    int64_t pos = 0;
    Object *key, *v;
    while (dict_next(ev->globals, &pos, &key, &v)) {
        const char *name = NULL;
        for (int i = 0; i < ev->nnames && !name; i++)
            if (ev->names[i].key == key)
                name = ev->names[i].name;
        /* Each variable is deleted from the dict in turn, and the dict's
           reference to its value given back. */
        incref(v);
        Hooks h = globals_begin(ev);
        object_delitem(ev->globals, key);
        globals_end(h);
        decref(v);
        step(ev, (EStep){ .kind = ESTEP_STORE, .name = name, .old = v });
    }
    Quiet q = quiet_begin();
    decref(ev->globals);
    quiet_end(q);
    free(ev->names);
    ev->globals = NULL;
    ev->names = NULL;
    ev->nnames = ev->names_cap = 0;
}

/* The names' strs are immortal and interned: they are freed with the
   other immortal interned strs, after the last collection, since a cycle
   it frees may still refer to one. */
void eval_clear_interned(void)
{
    Quiet q = quiet_begin();
    str_interned_clear();
    quiet_end(q);
}

bool eval_next_var(const Eval *ev, int64_t *pos, const char **name, Object **value)
{
    Object *key;
    if (!ev->globals || !dict_next(ev->globals, pos, &key, value))
        return false;
    *name = "?";
    for (int i = 0; i < ev->nnames; i++)
        if (ev->names[i].key == key)
            *name = ev->names[i].name;
    return true;
}

bool eval_had_vars(const Eval *ev)
{
    return ev->globals && ((const DictObject *)ev->globals)->keys != NULL;
}

/* The name's str object, made once for all its uses: the evaluator's
   stand-in for CPython's co_names. The node keeps its number, so that
   running the program finds the key without comparing C strings. */
static void intern_name(Eval *ev, const Expr *e)
{
    int ix = 0;
    while (ix < ev->nnames && strcmp(ev->names[ix].name, e->v.Name.id) != 0)
        ix++;
    if (ix == ev->nnames) {
        if (ev->nnames == ev->names_cap) {
            ev->names_cap = ev->names_cap ? 2 * ev->names_cap : 16;
            ev->names = realloc(ev->names, sizeof *ev->names * (size_t)ev->names_cap);
            if (!ev->names) {
                perror("minipy");
                exit(2);
            }
        }
        /* Interned and immortal, as CPython interns the names in co_names
           (intern_strings() in Objects/codeobject.c). */
        Quiet q = quiet_begin();
        Object *key = str_intern_utf8(e->v.Name.id, (int64_t)strlen(e->v.Name.id), true);
        quiet_end(q);
        ev->names[ev->nnames++] = (EName){ e->v.Name.id, key };
    }
    ((Expr *)e)->v.Name.ix = ix + 1;   /* the tree is the evaluator's to annotate */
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

/* CPython refuses an int literal of more than 4300 digits when it
   compiles, with the message of its int-to-string limit and a hint. */
#define MAX_LITERAL_DIGITS 4300

/* The functions a program can call. They are not objects yet, so a call
   names one directly, and the name alone is not a value, except str and
   type, which are also types. */
static const char *const functions[] = { "print", "type", "len", "str", "repr", "hash" };

static bool is_function(const char *name)
{
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; i++)
        if (strcmp(name, functions[i]) == 0)
            return true;
    return false;
}

/* The methods a program can call, on a list: xs.append(v) and xs.pop().
   There are no attributes yet, so the call names the method directly. */
static bool is_method_call(const Expr *e)
{
    if (e->kind != Call_kind || e->v.Call.func->kind != Attribute_kind)
        return false;
    const char *attr = e->v.Call.func->v.Attribute.attr;
    return strcmp(attr, "append") == 0 || strcmp(attr, "pop") == 0;
}

/* gc.collect() and sys.intern() and the rest of the functions below,
   after import gc or import sys: the two modules minipy has. Modules are
   not objects yet, so a call is recognized by its shape, as the methods
   are, and only these names, with this many arguments, get through
   eval_check(). */
const ModuleFunction module_functions[NMODULE_FUNCTIONS] = {
    { "gc", "collect", 0, 1 }, { "gc", "get_count", 0, 0 }, { "gc", "get_threshold", 0, 0 },
    { "gc", "set_threshold", 1, 3 }, { "gc", "enable", 0, 0 }, { "gc", "disable", 0, 0 },
    { "gc", "isenabled", 0, 0 },
    { "sys", "getrefcount", 1, 1 }, { "sys", "intern", 1, 1 },
    { "sys", "_is_immortal", 1, 1 }, { "sys", "_is_interned", 1, 1 },
};

static const char *const module_names[] = { "gc", "sys" };
#define NMODULES 2

static int module_index(const char *name)
{
    for (int i = 0; i < NMODULES; i++)
        if (strcmp(name, module_names[i]) == 0)
            return i;
    return -1;
}

/* The function e calls, NULL if it is not gc.NAME(...) or sys.NAME(...)
   at all, or &unknown_function for a name not in the table. */
static const ModuleFunction unknown_function = { NULL, NULL, 0, 0 };

static const ModuleFunction *module_call(const Expr *e)
{
    if (e->kind != Call_kind || e->v.Call.func->kind != Attribute_kind)
        return NULL;
    const Expr *m = e->v.Call.func->v.Attribute.value;
    if (m->kind != Name_kind || module_index(m->v.Name.id) < 0)
        return NULL;
    const char *attr = e->v.Call.func->v.Attribute.attr;
    for (size_t i = 0; i < NMODULE_FUNCTIONS; i++)
        if (strcmp(m->v.Name.id, module_functions[i].module) == 0 &&
            strcmp(attr, module_functions[i].name) == 0)
            return &module_functions[i];
    return &unknown_function;
}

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
    switch (e->kind) {
    case BoolOp_kind:
        return check_list(ev, e->v.BoolOp.values);
    case BinOp_kind:
        if (e->v.BinOp.op == MatMult)
            return fail(ev, e->pos, "'@' is not supported");
        return check_expr(ev, e->v.BinOp.left) && check_expr(ev, e->v.BinOp.right);
    case UnaryOp_kind:
        return check_expr(ev, e->v.UnaryOp.operand);
    case IfExp_kind:
        return check_expr(ev, e->v.IfExp.test) && check_expr(ev, e->v.IfExp.body) &&
               check_expr(ev, e->v.IfExp.orelse);
    case Compare_kind:
        return check_expr(ev, e->v.Compare.left) && check_list(ev, e->v.Compare.comparators);
    case Constant_kind:
        switch (e->v.Constant.kind) {
        case CONST_INT:
            if (e->v.Constant.len > MAX_LITERAL_DIGITS)
                return fail(ev, e->pos, "Exceeds the limit (%d digits) for integer string "
                            "conversion: value has %d digits; use "
                            "sys.set_int_max_str_digits() to increase the limit - Consider "
                            "hexadecimal for huge integer literals to avoid decimal "
                            "conversion limits.", MAX_LITERAL_DIGITS, e->v.Constant.len);
            return true;
        case CONST_TRUE: case CONST_FALSE: case CONST_NONE: case CONST_FLOAT:
        case CONST_STR:
            return true;
        case CONST_ELLIPSIS: return fail(ev, e->pos, "'...' is not supported yet");
        }
        return true;
    case Name_kind:
        if (module_index(e->v.Name.id) >= 0 && ev->imports[module_index(e->v.Name.id)])
            return fail(ev, e->pos, "modules are not objects yet: %s can only be used "
                        "in calls such as %s", e->v.Name.id,
                        strcmp(e->v.Name.id, "gc") == 0 ? "gc.collect()" : "sys.intern(s)");
        if (is_function(e->v.Name.id) && strcmp(e->v.Name.id, "str") != 0 &&
            strcmp(e->v.Name.id, "type") != 0)
            return fail(ev, e->pos, "functions are not objects yet: %s can only be called",
                        e->v.Name.id);
        intern_name(ev, e);
        return true;
    case Call_kind:
        if (e->v.Call.keywords.n)
            return fail(ev, e->pos, "keyword arguments are not supported yet");
        if (is_method_call(e))
            return check_expr(ev, e->v.Call.func->v.Attribute.value) &&
                   check_list(ev, e->v.Call.args);
        const ModuleFunction *mf = module_call(e);
        if (mf == &unknown_function) {
            const char *module = e->v.Call.func->v.Attribute.value->v.Name.id;
            return fail(ev, e->pos, "%s.%s() is not supported; minipy's %s", module,
                        e->v.Call.func->v.Attribute.attr,
                        strcmp(module, "gc") == 0
                            ? "gc has collect(), get_count(), get_threshold(), "
                              "set_threshold(), enable(), disable() and isenabled()"
                            : "sys has getrefcount(), intern(), _is_immortal() and "
                              "_is_interned()");
        }
        if (mf) {
            if (e->v.Call.args.n < mf->min_args || e->v.Call.args.n > mf->max_args)
                return fail(ev, e->pos, "%s.%s() takes %s", mf->module, mf->name,
                            mf->max_args == 0 ? "no arguments"
                            : mf->max_args == 1 && mf->min_args == 1 ? "exactly one argument"
                            : mf->min_args == 0 ? "at most 1 argument" : "1 to 3 arguments");
            return check_list(ev, e->v.Call.args);
        }
        if (is_call_to(e, "type") && e->v.Call.args.n != 1)
            return fail(ev, e->pos, "type() takes one argument here");
        if (is_call_to(e, "str") && e->v.Call.args.n > 1)
            return fail(ev, e->pos, "str() takes at most one argument here");
        if (e->v.Call.func->kind != Name_kind || !is_function(e->v.Call.func->v.Name.id))
            return fail(ev, e->pos, "calls are not supported yet, except print(), type(), "
                        "len(), str(), repr(), hash(), a list's append() and pop(), "
                        "and gc's and sys's functions");
        return check_list(ev, e->v.Call.args);
    case List_kind:
        return check_list(ev, e->v.List.elts);
    case Tuple_kind:
        return check_list(ev, e->v.Tuple.elts);
    case Dict_kind:
        return check_list(ev, e->v.Dict.keys) && check_list(ev, e->v.Dict.values);
    case Set_kind:
        return fail(ev, e->pos, "set displays are not supported yet");
    case Attribute_kind:
        return fail(ev, e->pos, "attributes are not supported yet");
    case Subscript_kind:
        if (e->v.Subscript.slice->kind == Slice_kind)
            return fail(ev, e->pos, "slices are not supported yet");
        return check_expr(ev, e->v.Subscript.value) && check_expr(ev, e->v.Subscript.slice);
    case Slice_kind:
        return fail(ev, e->pos, "slices are not supported yet");
    }
    return true;
}

static bool check_body(Eval *ev, StmtList body, int loops);

/* A call names its function directly, so a variable of that name would
   not change what the call does, as it would in Python. */
static bool check_target(Eval *ev, const Expr *t)
{
    if (t->kind == Subscript_kind) {
        if (t->v.Subscript.slice->kind == Slice_kind)
            return fail(ev, t->pos, "slices are not supported yet");
        return check_expr(ev, t->v.Subscript.value) && check_expr(ev, t->v.Subscript.slice);
    }
    if (t->kind != Name_kind)
        return fail(ev, t->pos, "only names and subscripts can be assigned to yet");
    if (is_function(t->v.Name.id))
        return fail(ev, t->pos, "assigning to '%s' is not supported yet", t->v.Name.id);
    intern_name(ev, t);
    return true;
}

/* del t: a name, an item, or a tuple or list of targets. */
static bool check_del_target(Eval *ev, const Expr *t)
{
    switch (t->kind) {
    case Subscript_kind:
        return check_target(ev, t);
    case Tuple_kind: case List_kind: {
        ExprList l = t->kind == Tuple_kind ? t->v.Tuple.elts : t->v.List.elts;
        for (int i = 0; i < l.n; i++)
            if (!check_del_target(ev, l.items[i]))
                return false;
        return true;
    }
    case Name_kind:
        if (is_function(t->v.Name.id))
            return fail(ev, t->pos, "deleting '%s' is not supported yet", t->v.Name.id);
        intern_name(ev, t);
        return true;
    default:
        return fail(ev, t->pos, "attributes are not supported yet");
    }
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
    case Import_kind:
        for (int i = 0; i < s->v.Import.names.n; i++) {
            int m = module_index(s->v.Import.names.items[i]->name);
            if (m < 0)
                return fail(ev, s->v.Import.names.items[i]->pos,
                            "no modules yet but gc and sys");
            ev->imports[m] = true;
        }
        return true;
    case Assign_kind:
        for (int i = 0; i < s->v.Assign.targets.n; i++)
            if (!check_target(ev, s->v.Assign.targets.items[i]))
                return false;
        return check_expr(ev, s->v.Assign.value);
    case AugAssign_kind:
        if (!check_target(ev, s->v.AugAssign.target))
            return false;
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
    case Delete_kind:
        for (int i = 0; i < s->v.Delete.targets.n; i++)
            if (!check_del_target(ev, s->v.Delete.targets.items[i]))
                return false;
        return true;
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

static Object *raise(Eval *ev, Pos pos);

static Object *name_key(const Eval *ev, const Expr *e)
{
    return ev->names[e->v.Name.ix - 1].key;
}

/* Bind the name to value in the globals dict, as CPython's STORE_NAME
   does at module level. The dict takes its own reference; the caller's
   is given back here, so the variable ends up owning exactly one. */
static bool store(Eval *ev, const Expr *target, Object *value)
{
    Object *key = name_key(ev, target), *old = peek(ev, key);
    if (old)
        incref(old);            /* so the step can name it, freed or not */
    Hooks h = globals_begin(ev);
    int r = dict_setitem(ev->globals, key, value);
    globals_end(h);
    if (r < 0) {
        decref(value);
        if (old)
            decref(old);
        raise(ev, target->pos);   /* not reached: a str always hashes */
        return false;
    }
    decref(value);
    if (old)
        decref(old);            /* the old value, which the dict let go of */
    step(ev, (EStep){ .kind = ESTEP_STORE, .name = ev->names[target->v.Name.ix - 1].name,
                      .value = value, .old = old });
    return true;
}

/* del name: CPython's DELETE_NAME, with its NameError if the name is not
   in the dict. The tracers see it as a store of nothing. */
static bool delete_name(Eval *ev, const Expr *target)
{
    Object *key = name_key(ev, target), *old = peek(ev, key);
    if (!old)
        return fail(ev, target->pos, "NameError: name '%s' is not defined", target->v.Name.id);
    incref(old);
    Hooks h = globals_begin(ev);
    int r = object_delitem(ev->globals, key);
    globals_end(h);
    if (r < 0) {
        decref(old);
        raise(ev, target->pos);
        return false;
    }
    decref(old);
    step(ev, (EStep){ .kind = ESTEP_STORE, .name = ev->names[target->v.Name.ix - 1].name,
                      .old = old });
    return true;
}

/* The names a program can use without assigning them: the types, and
   NotImplemented. */
Object *eval_builtin(const char *name)
{
    if (strcmp(name, "int") == 0)
        return &Int_Type.base;
    if (strcmp(name, "bool") == 0)
        return &Bool_Type.base;
    if (strcmp(name, "float") == 0)
        return &Float_Type.base;
    if (strcmp(name, "str") == 0)
        return &Str_Type.base;
    if (strcmp(name, "type") == 0)
        return &Type_Type.base;
    if (strcmp(name, "NotImplemented") == 0)
        return NotImplemented;
    return NULL;
}

/* ----------------------------------------------------------- operators */

/* The evaluator does not know what an operator does to which types: it
   finds the slot for the operator and binary_op() asks the operands'
   types. This table maps each operator to its slot. */
static size_t operator_slot(Operator op)
{
    switch (op) {
    case Add: return NB_SLOT(nb_add);
    case Sub: return NB_SLOT(nb_subtract);
    case Mult: return NB_SLOT(nb_multiply);
    case Mod: return NB_SLOT(nb_remainder);
    case Pow: return NB_SLOT(nb_power);
    case LShift: return NB_SLOT(nb_lshift);
    case RShift: return NB_SLOT(nb_rshift);
    case BitOr: return NB_SLOT(nb_or);
    case BitXor: return NB_SLOT(nb_xor);
    case BitAnd: return NB_SLOT(nb_and);
    case FloorDiv: return NB_SLOT(nb_floor_divide);
    case Div: return NB_SLOT(nb_true_divide);
    case MatMult: break;                /* refused by eval_check() */
    }
    return NB_SLOT(nb_add);
}

/* A slot failed: report its error at this node. */
static Object *raise(Eval *ev, Pos pos)
{
    fail(ev, pos, "%s", err_take());
    return NULL;
}

void eval_fail(Eval *ev, Pos pos)
{
    raise(ev, pos);
}

static Object *binop(Eval *ev, Pos pos, Operator op, bool inplace, Object *a, Object *b)
{
    char name[4];
    snprintf(name, sizeof name, "%s%s", operator_symbol(op), inplace ? "=" : "");
    Object *r = inplace ? inplace_op(a, b, operator_slot(op), name)
                        : binary_op(a, b, operator_slot(op), name);
    return r ? r : raise(ev, pos);
}

static Object *compare(Eval *ev, Pos pos, CmpOperator op, Object *a, Object *b)
{
    static const CmpOp cmp[] = { [Eq] = CMP_EQ, [NotEq] = CMP_NE, [Lt] = CMP_LT,
                                 [LtE] = CMP_LE, [Gt] = CMP_GT, [GtE] = CMP_GE };
    if (op == Is || op == IsNot)        /* not a slot: the pointers */
        return bool_from((a == b) == (op == Is));
    if (op == In || op == NotIn) {      /* the right operand's sq_contains */
        int r = object_contains(b, a);
        if (r < 0)
            return raise(ev, pos);
        return bool_from((r == 1) == (op == In));
    }
    Object *r = rich_compare(a, b, cmp[op]);
    return r ? r : raise(ev, pos);
}

/* is_true(), with an error reported at pos. */
static bool truth(Eval *ev, Pos pos, Object *v, bool *out)
{
    int t = is_true(v);
    if (t < 0) {
        raise(ev, pos);
        return false;
    }
    *out = t;
    return true;
}

/* --------------------------------------------------------- expressions */

static Object *eval(Eval *ev, const Expr *e);

/* The expressions' values, left to right, in an array the caller frees;
   NULL if one failed. */
static Object **eval_all(Eval *ev, ExprList l)
{
    Object **values = malloc(sizeof *values * (size_t)(l.n ? l.n : 1));
    if (!values) {
        perror("minipy");
        exit(2);
    }
    for (int i = 0; i < l.n; i++) {
        values[i] = eval(ev, l.items[i]);
        if (!values[i]) {
            while (i-- > 0)
                decref(values[i]);
            free(values);
            return NULL;
        }
    }
    return values;
}

/* print(a, b): str() of each argument written as UTF-8, separated by
   spaces. Returns None, like Python's. The tree walker passes the call's
   node, and with it the references to the arguments, each given back once
   it is printed. */
Object *eval_print(Eval *ev, const Expr *call, Object **values, int nvalues)
{
    /* One argument at a time, the separator first, as CPython writes
       them: one that fails (an int past 4300 digits, a str holding a
       surrogate) stops print() with what came before it already
       written. */
    char line[256];
    int n = 0;
    bool ok = true;
    line[0] = '\0';
    for (int i = 0; i < nvalues; i++) {
        char *text = NULL;
        int64_t len = 0;
        if (ok) {
            if (i && ev->out)
                fputc(' ', ev->out);
            /* str() of the value; for a type with no str slot that is its
               repr, written without making a str object of it. */
            if (values[i]->type->str) {
                Object *s = object_str(values[i]);
                if (s) {
                    text = str_as_utf8(s, &len, true);
                    decref(s);
                }
            } else {
                text = object_repr_alloc(values[i]);
                len = text ? (int64_t)strlen(text) : 0;
            }
            ok = text != NULL;
        }
        if (text && ev->out)
            fwrite(text, 1, (size_t)len, ev->out);
        if (text && n < (int)sizeof line)   /* the trace's copy may be cut short */
            n += snprintf(line + n, sizeof line - (size_t)n, "%s%s", i ? " " : "", text);
        free(text);
        if (call)
            decref(values[i]);
    }
    if (!ok)
        return NULL;
    if (ev->out)
        fputc('\n', ev->out);
    if (call)
        step(ev, (EStep){ .kind = ESTEP_PRINT, .expr = call, .text = line });
    return incref(None);
}

static Object *print(Eval *ev, const Expr *call)
{
    Object **values = eval_all(ev, call->v.Call.args);
    if (!values)
        return NULL;
    Object *r = eval_print(ev, call, values, call->v.Call.args.n);
    free(values);
    return r ? r : raise(ev, call->pos);
}

/* len(), str(), repr() and hash() of one argument, already evaluated. */
Object *eval_call_one(const char *name, Object *a)
{
    if (strcmp(name, "type") == 0)
        return incref(&a->type->base);
    if (strcmp(name, "str") == 0)
        return object_str(a);
    if (strcmp(name, "repr") == 0) {
        char *text = object_repr_alloc(a);
        if (!text)
            return NULL;
        Object *r = str_from_utf8(text, (int64_t)strlen(text));
        free(text);
        return r;
    }
    int64_t n = strcmp(name, "len") == 0 ? object_length(a) : object_hash(a);
    if (n == -1)
        return NULL;
    return int_new(n);
}

Object *eval_list_method(Object *list, const char *name, Object **args, int n)
{
    if (strcmp(name, "append") == 0) {
        if (n == 1)
            return list_append(list, args[0]);
        err_format("TypeError: list.append() takes exactly one argument (%d given)", n);
        return NULL;
    }
    if (n <= 1)
        return list_pop(list, n == 1, n == 1 ? args[0] : NULL);
    err_format("TypeError: pop expected at most 1 argument, got %d", n);
    return NULL;
}

/* xs.append(v), xs.pop(), xs.pop(i), in CPython's order: the object,
   then looking the method up (which fails on anything but a list: only a
   list has these methods), then the arguments, then the call, which
   checks how many arguments it got. */
static Object *method_call(Eval *ev, const Expr *e)
{
    const char *attr = e->v.Call.func->v.Attribute.attr;
    ExprList args = e->v.Call.args;
    Object *o = eval(ev, e->v.Call.func->v.Attribute.value), *r = NULL;
    if (!o)
        return NULL;
    if (!is_list(o)) {
        err_format("AttributeError: '%s' object has no attribute '%s'", o->type->name, attr);
        decref(o);
        return raise(ev, e->pos);
    }
    Object **a = calloc((size_t)(args.n ? args.n : 1), sizeof *a);
    if (!a) {
        perror("minipy");
        exit(2);
    }
    int n = 0;
    for (; n < args.n; n++)
        if (!(a[n] = eval(ev, args.items[n])))
            goto done;
    r = eval_list_method(o, attr, a, n);
    if (!r)
        raise(ev, e->pos);
done:
    while (n-- > 0)
        decref(a[n]);
    free(a);
    decref(o);
    return r;
}

/* [a, b] and (a, b): the items evaluated left to right, then the list or
   tuple made, which takes over their references. */
static Object *display(Eval *ev, const Expr *e)
{
    ExprList elts = e->kind == List_kind ? e->v.List.elts : e->v.Tuple.elts;
    Object **items = malloc(sizeof *items * (size_t)(elts.n ? elts.n : 1));
    if (!items) {
        perror("minipy");
        exit(2);
    }
    for (int i = 0; i < elts.n; i++) {
        items[i] = eval(ev, elts.items[i]);
        if (!items[i]) {
            while (i-- > 0)
                decref(items[i]);
            free(items);
            return NULL;
        }
    }
    Object *r = e->kind == List_kind ? list_from(items, elts.n) : tuple_from(items, elts.n);
    free(items);
    return r;
}

/* {k: v, ...}: each key, then its value, left to right, as CPython
   evaluates them; then the dict is made, which takes over their
   references. */
static Object *dict_display(Eval *ev, const Expr *e)
{
    int n = e->v.Dict.keys.n;
    Object **kv = malloc(sizeof *kv * (size_t)(n ? 2 * n : 1));
    if (!kv) {
        perror("minipy");
        exit(2);
    }
    for (int i = 0; i < 2 * n; i++) {
        ExprList l = i % 2 ? e->v.Dict.values : e->v.Dict.keys;
        kv[i] = eval(ev, l.items[i / 2]);
        if (!kv[i]) {
            while (i-- > 0)
                decref(kv[i]);
            free(kv);
            return NULL;
        }
    }
    Object *r = dict_from(kv, n);
    free(kv);
    return r ? r : raise(ev, e->pos);
}

/* An argument of a gc function that CPython converts to a C int. */
static bool gc_int_arg(Object *a, int *out)
{
    int64_t v;
    if (!is_int(a)) {
        err_format("TypeError: '%s' object cannot be interpreted as an integer",
                   a->type->name);
        return false;
    }
    if (!int_as_int64(a, &v) || v < INT32_MIN || v > INT32_MAX) {
        err_format("OverflowError: Python int too large to convert to C int");
        return false;
    }
    *out = (int)v;
    return true;
}

static Object *ints_tuple(int64_t a, int64_t b, int64_t c)
{
    Object *items[] = { int_new(a), int_new(b), int_new(c) };
    return tuple_from(items, 3);
}

/* sys's functions. Each takes one argument, and whoever calls holds a
   reference to it, which sys.getrefcount() counts, as CPython's does: the
   count is one higher than the references the program holds. */
static Object *sys_function(const char *name, Object *a)
{
    if (strcmp(name, "getrefcount") == 0)
        return int_new(a->refcnt);
    if (strcmp(name, "_is_immortal") == 0)
        return bool_from(is_immortal(a));
    if (!is_str(a)) {
        err_format("TypeError: %s() argument must be str, not %s", name, a->type->name);
        return NULL;
    }
    if (strcmp(name, "intern") == 0)
        return str_intern(incref(a), false);    /* takes a reference */
    return bool_from(((StrObject *)a)->interned != STR_NOT_INTERNED);
}

/* gc.NAME(...) and sys.NAME(...), with a number of arguments that
   eval_check() has checked. */
Object *eval_module_function(const ModuleFunction *mf, Object **args, int n)
{
    if (strcmp(mf->module, "sys") == 0)
        return sys_function(mf->name, args[0]);
    const char *name = mf->name;
    GCGeneration *g = gc_generations;
    if (strcmp(name, "collect") == 0) {
        int generation = NUM_GENERATIONS - 1;
        if (n == 1 && !gc_int_arg(args[0], &generation))
            return NULL;
        if (generation < 0 || generation >= NUM_GENERATIONS) {
            err_format("ValueError: invalid generation");
            return NULL;
        }
        return int_new(gc_collect_generation(generation));
    }
    if (strcmp(name, "get_count") == 0)
        return ints_tuple(g[0].count, g[1].count, g[2].count);
    if (strcmp(name, "get_threshold") == 0)
        return ints_tuple(g[0].threshold, g[1].threshold, g[2].threshold);
    if (strcmp(name, "set_threshold") == 0) {
        int t[3];
        for (int i = 0; i < n; i++)
            if (!gc_int_arg(args[i], &t[i]))
                return NULL;
        for (int i = 0; i < n; i++)
            g[i].threshold = t[i];
        return incref(None);
    }
    if (strcmp(name, "isenabled") == 0)
        return bool_from(gc_enabled);
    gc_enabled = strcmp(name, "enable") == 0;
    return incref(None);
}

static Object *module_function(Eval *ev, const Expr *e, const ModuleFunction *mf)
{
    if (!ev->imported[module_index(mf->module)]) {
        fail(ev, e->pos, "NameError: name '%s' is not defined", mf->module);
        return NULL;
    }
    int n = e->v.Call.args.n;
    Object **args = eval_all(ev, e->v.Call.args);
    if (!args)
        return NULL;
    Object *r = eval_module_function(mf, args, n);
    for (int i = 0; i < n; i++)
        decref(args[i]);
    free(args);
    return r ? r : raise(ev, e->pos);
}

static Object *call(Eval *ev, const Expr *e)
{
    if (is_method_call(e))
        return method_call(ev, e);
    const ModuleFunction *mf = module_call(e);
    if (mf)
        return module_function(ev, e, mf);
    const char *name = e->v.Call.func->v.Name.id;
    ExprList args = e->v.Call.args;
    if (strcmp(name, "print") == 0)
        return print(ev, e);
    if (strcmp(name, "str") == 0 && args.n == 0)
        return str_from_utf8("", 0);
    if (args.n != 1) {          /* type() and str() were checked before */
        fail(ev, e->pos, "TypeError: %s() takes exactly one argument (%d given)", name, args.n);
        return NULL;
    }
    Object *a = eval(ev, args.items[0]);
    if (!a)
        return NULL;
    Object *r = eval_call_one(name, a);
    decref(a);
    return r ? r : raise(ev, e->pos);
}

static Object *eval_inner(Eval *ev, const Expr *e)
{
    Object *a, *b, *r;
    bool t;
    switch (e->kind) {
    case Constant_kind:
        switch (e->v.Constant.kind) {
        case CONST_TRUE: return incref(True);
        case CONST_FALSE: return incref(False);
        case CONST_NONE: return incref(None);
        case CONST_FLOAT: return float_new(e->v.Constant.f);
        case CONST_STR:
            /* A constant made of letters, digits and underscores is
               interned, as CPython's compiler interns it (intern_constants()
               in Objects/codeobject.c); any other str is made each time. */
            if (str_is_identifier_like(e->v.Constant.s, e->v.Constant.len))
                return str_intern_utf8(e->v.Constant.s, e->v.Constant.len, false);
            return str_from_utf8(e->v.Constant.s, e->v.Constant.len);
        default:
            /* An int object each time, unless it is a small int. */
            r = int_from_decimal(e->v.Constant.s, e->v.Constant.len);
            return r ? r : raise(ev, e->pos);
        }
    case Name_kind: {
        Object *v;
        Hooks h = globals_begin(ev);
        int r = dict_getitem_ref(ev->globals, name_key(ev, e), &v);
        globals_end(h);
        if (r < 0)
            return raise(ev, e->pos);
        if (v)
            return v;
        Object *t = eval_builtin(e->v.Name.id);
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
        switch (e->v.UnaryOp.op) {
        case Not:
            r = truth(ev, e->pos, a, &t) ? bool_from(!t) : NULL;
            break;
        case USub:
            r = unary_op(a, NB_SLOT(nb_negative), "-");
            break;
        case UAdd:
            r = unary_op(a, NB_SLOT(nb_positive), "+");
            break;
        default:
            r = unary_op(a, NB_SLOT(nb_invert), "~");
            break;
        }
        decref(a);
        return r || ev->error ? r : raise(ev, e->pos);
    case BoolOp_kind:
        /* and: the first false operand, or the last; or: the first true
           one, or the last. The ones passed over are given back. */
        for (int i = 0; i < e->v.BoolOp.values.n; i++) {
            r = eval(ev, e->v.BoolOp.values.items[i]);
            if (!r || i == e->v.BoolOp.values.n - 1)
                return r;
            if (!truth(ev, e->pos, r, &t)) {
                decref(r);
                return NULL;
            }
            if ((e->v.BoolOp.op == And) != t)
                return r;
            decref(r);
        }
        return NULL;
    case Compare_kind:
        /* a < b < c is a < b and b < c, with b evaluated once. The value
           is the last comparison's, or the first false one's. */
        a = eval(ev, e->v.Compare.left);
        if (!a)
            return NULL;
        r = NULL;
        for (int i = 0; i < e->v.Compare.ops.n; i++) {
            b = eval(ev, e->v.Compare.comparators.items[i]);
            if (b)
                r = compare(ev, e->pos, e->v.Compare.ops.items[i], a, b);
            decref(a);
            a = b;
            if (!r || i == e->v.Compare.ops.n - 1)
                break;
            if (!truth(ev, e->pos, r, &t) || !t) {
                if (ev->error) {
                    decref(r);
                    r = NULL;
                }
                break;
            }
            decref(r);
            r = NULL;
        }
        if (a)
            decref(a);
        return r;
    case IfExp_kind:
        a = eval(ev, e->v.IfExp.test);
        if (!a)
            return NULL;
        bool ok = truth(ev, e->pos, a, &t);
        decref(a);
        if (!ok)
            return NULL;
        return eval(ev, t ? e->v.IfExp.body : e->v.IfExp.orelse);
    case Call_kind:
        return call(ev, e);
    case List_kind:
    case Tuple_kind:
        return display(ev, e);
    case Dict_kind:
        return dict_display(ev, e);
    case Subscript_kind:
        a = eval(ev, e->v.Subscript.value);
        if (!a)
            return NULL;
        b = eval(ev, e->v.Subscript.slice);
        if (!b) {
            decref(a);
            return NULL;
        }
        r = object_getitem(a, b);
        decref(a);
        decref(b);
        return r ? r : raise(ev, e->pos);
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
    bool ok = truth(ev, e->pos, v, out);
    decref(v);
    return ok;
}

/* t[k] = v, for an assignment's target: the container and the key are
   evaluated after the value, as in Python. */
static bool store_item(Eval *ev, const Expr *t, Object *v)
{
    Object *o = eval(ev, t->v.Subscript.value), *k;
    if (!o)
        return false;
    if (!(k = eval(ev, t->v.Subscript.slice))) {
        decref(o);
        return false;
    }
    int r = object_setitem(o, k, v);
    decref(o);
    decref(k);
    if (r < 0)
        raise(ev, t->pos);
    return r == 0;
}

/* del t: o[k] deleted, the container and key evaluated first; a tuple
   or list of targets deleted one at a time, left to right, as CPython
   compiles it. */
static bool del_target(Eval *ev, const Expr *t)
{
    if (t->kind == Name_kind)
        return delete_name(ev, t);
    if (t->kind == Tuple_kind || t->kind == List_kind) {
        ExprList l = t->kind == Tuple_kind ? t->v.Tuple.elts : t->v.List.elts;
        for (int i = 0; i < l.n; i++)
            if (!del_target(ev, l.items[i]))
                return false;
        return true;
    }
    Object *o = eval(ev, t->v.Subscript.value), *k;
    if (!o)
        return false;
    if (!(k = eval(ev, t->v.Subscript.slice))) {
        decref(o);
        return false;
    }
    int r = object_delitem(o, k);
    decref(o);
    decref(k);
    if (r < 0)
        raise(ev, t->pos);
    return r == 0;
}

/* t[k] += v: the container and key once, then get, operate, set. */
static bool aug_assign_item(Eval *ev, const Stmt *s)
{
    const Expr *t = s->v.AugAssign.target;
    Object *o = eval(ev, t->v.Subscript.value), *k = NULL, *old = NULL, *v = NULL, *r = NULL;
    bool ok = false;
    if (!o)
        return false;
    if (!(k = eval(ev, t->v.Subscript.slice)))
        goto done;
    if (!(old = object_getitem(o, k))) {
        raise(ev, t->pos);
        goto done;
    }
    if (!(v = eval(ev, s->v.AugAssign.value)))
        goto done;
    if (!(r = binop(ev, s->pos, s->v.AugAssign.op, true, old, v)))
        goto done;
    if (object_setitem(o, k, r) < 0) {
        raise(ev, s->pos);
        goto done;
    }
    ok = true;
done:
    decref(o);
    if (k)
        decref(k);
    if (old)
        decref(old);
    if (v)
        decref(v);
    if (r)
        decref(r);
    return ok;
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
            const Expr *t = s->v.Assign.targets.items[i];
            bool last = i == s->v.Assign.targets.n - 1;
            if (t->kind == Name_kind) {
                if (!store(ev, t, last ? v : incref(v))) {
                    if (!last)
                        decref(v);
                    return FLOW_ERROR;
                }
                continue;
            }
            if (!store_item(ev, t, v)) {
                decref(v);
                return FLOW_ERROR;
            }
            if (last)
                decref(v);
        }
        return FLOW_NEXT;
    case AugAssign_kind: {
        const Expr *target = s->v.AugAssign.target;
        if (target->kind == Subscript_kind)
            return aug_assign_item(ev, s) ? FLOW_NEXT : FLOW_ERROR;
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
        return store(ev, target, r) ? FLOW_NEXT : FLOW_ERROR;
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
    case Delete_kind:
        for (int i = 0; i < s->v.Delete.targets.n; i++)
            if (!del_target(ev, s->v.Delete.targets.items[i]))
                return FLOW_ERROR;
        return FLOW_NEXT;
    case Pass_kind:
        return FLOW_NEXT;
    case Import_kind:           /* gc or sys, which eval_check() let through */
        for (int i = 0; i < s->v.Import.names.n; i++)
            ev->imported[module_index(s->v.Import.names.items[i]->name)] = true;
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
    /* Between statements no container is half made and the evaluator
       holds no value of its own: the place for the collection gc_alloc()
       asked for. */
    if (gc_scheduled)
        gc_collect_scheduled();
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

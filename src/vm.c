#include <stdlib.h>
#include <string.h>

#include "gc.h"
#include "opcode.h"
#include "vm.h"

/* ------------------------------------------- the things a program can call */

/* print, len, xs.append, gc.collect: a C function in an object, because the
   stack holds nothing but objects. They are static and immortal. eval_check()
   still refuses a program that uses one as a value, so a program never sees
   them; lesson 23 makes functions ordinary objects. */
typedef struct Builtin Builtin;
typedef Object *(*CFunction)(Eval *ev, const Builtin *self, Object **args, int n);
struct Builtin {
    Object base;
    const char *name;           /* as its repr shows it */
    CFunction function;
    const ModuleFunction *module_function;
};

typedef struct { Object base; const char *name; } ModuleObject;

static int builtin_repr(Object *self, char *buf, size_t size)
{
    const Builtin *b = (const Builtin *)self;
    return snprintf(buf, size, strchr(b->name, '\'') ? "<%s>" : "<built-in function %s>", b->name);
}

static int module_repr(Object *self, char *buf, size_t size)
{
    return snprintf(buf, size, "<module '%s' (built-in)>", ((const ModuleObject *)self)->name);
}

static TypeObject Builtin_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "builtin_function_or_method",
    .dealloc = static_dealloc, .repr = builtin_repr,
};
static TypeObject Module_Type = {
    .base = STATIC_HEADER(&Type_Type), .name = "module",
    .dealloc = static_dealloc, .repr = module_repr,
};

static ModuleObject modules[] = {
    { STATIC_HEADER(&Module_Type), "gc" }, { STATIC_HEADER(&Module_Type), "sys" },
};
#define NMODULES (int)(sizeof modules / sizeof modules[0])

static Object *print(Eval *ev, const Builtin *self, Object **args, int n)
{
    (void)self;
    return eval_print(ev, NULL, args, n);
}

/* len, repr and hash: one argument. */
static Object *one_argument(Eval *ev, const Builtin *self, Object **args, int n)
{
    (void)ev;
    if (n != 1) {
        err_format("TypeError: %s() takes exactly one argument (%d given)", self->name, n);
        return NULL;
    }
    return eval_call_one(self->name, args[0]);
}

/* The list is the first argument: the stack held it in the self slot. */
static Object *append(Eval *ev, const Builtin *self, Object **args, int n)
{
    (void)ev, (void)self;
    return eval_list_method(args[0], "append", args + 1, n - 1);
}

static Object *pop(Eval *ev, const Builtin *self, Object **args, int n)
{
    (void)ev, (void)self;
    return eval_list_method(args[0], "pop", args + 1, n - 1);
}

/* xs.append or xs.pop without the list: the compiler asks for this only for
   a call with 30 arguments or more (STACK_USE_GUIDELINE), and neither takes
   as many. Lesson 23's functions will need a method object here. */
static Object *too_many(Eval *ev, const Builtin *self, Object **args, int n)
{
    (void)ev, (void)args;
    if (n <= 1) {
        err_format("SystemError: %s() was called without its list", self->name);
        return NULL;
    }
    return eval_list_method(NULL, self->name, args, n);
}

static Object *module_function(Eval *ev, const Builtin *self, Object **args, int n)
{
    (void)ev;
    return eval_module_function(self->module_function, args, n);
}

static Builtin builtins[] = {
    { STATIC_HEADER(&Builtin_Type), "print", print, NULL },
    { STATIC_HEADER(&Builtin_Type), "len", one_argument, NULL },
    { STATIC_HEADER(&Builtin_Type), "repr", one_argument, NULL },
    { STATIC_HEADER(&Builtin_Type), "hash", one_argument, NULL },
};
static Builtin append_method = { STATIC_HEADER(&Builtin_Type), "method 'append' of 'list' objects",
                                 append, NULL };
static Builtin pop_method = { STATIC_HEADER(&Builtin_Type), "method 'pop' of 'list' objects",
                              pop, NULL };
static Builtin append_alone = { STATIC_HEADER(&Builtin_Type), "append", too_many, NULL };
static Builtin pop_alone = { STATIC_HEADER(&Builtin_Type), "pop", too_many, NULL };

/* What a name means that no variable has. */
static Object *load_builtin(const char *name)
{
    for (size_t i = 0; i < sizeof builtins / sizeof builtins[0]; i++)
        if (strcmp(builtins[i].name, name) == 0)
            return &builtins[i].base;
    return eval_builtin(name);
}

static Object *import(const char *name)
{
    for (int i = 0; i < NMODULES; i++)
        if (strcmp(modules[i].name, name) == 0)
            return &modules[i].base;
    return NULL;                /* eval_check() lets no other through */
}

/* o.name, for what eval_check() lets through: a module's function or a
   list's method, which the caller passes the list to if with_self. */
static Object *attribute(Object *o, const char *name, bool with_self)
{
    static Builtin functions[NMODULE_FUNCTIONS];
    if (o->type == &Module_Type) {
        for (int i = 0; i < NMODULE_FUNCTIONS; i++) {
            const ModuleFunction *mf = &module_functions[i];
            if (strcmp(mf->module, ((ModuleObject *)o)->name) == 0 && strcmp(mf->name, name) == 0) {
                functions[i] = (Builtin){ STATIC_HEADER(&Builtin_Type), mf->name,
                                          module_function, mf };
                return &functions[i].base;
            }
        }
    } else if (is_list(o)) {
        if (strcmp(name, "append") == 0)
            return with_self ? &append_method.base : &append_alone.base;
        if (strcmp(name, "pop") == 0)
            return with_self ? &pop_method.base : &pop_alone.base;
    }
    err_format("AttributeError: '%s' object has no attribute '%s'", o->type->name, name);
    return NULL;
}

/* callable(args): the arguments are the stack's, and stay there. */
static Object *call(Eval *ev, Object *callable, Object **args, int n)
{
    if (callable->type == &Builtin_Type)
        return ((Builtin *)callable)->function(ev, (Builtin *)callable, args, n);
    if (callable == &Str_Type.base)
        return n == 0 ? str_from_utf8("", 0) : object_str(args[0]);
    if (callable == &Type_Type.base)
        return incref(&args[0]->type->base);
    err_format("TypeError: '%s' object is not callable", callable->type->name);
    return NULL;
}

/* ------------------------------------------------------------- the loop */

/* BINARY_OP's argument to the slot that does it. */
static const size_t slots[BINARY_OPS] = {
    NB_SLOT(nb_add), NB_SLOT(nb_and), NB_SLOT(nb_floor_divide), NB_SLOT(nb_lshift),
    0 /* @ */, NB_SLOT(nb_multiply), NB_SLOT(nb_remainder), NB_SLOT(nb_or), NB_SLOT(nb_power),
    NB_SLOT(nb_rshift), NB_SLOT(nb_subtract), NB_SLOT(nb_true_divide), NB_SLOT(nb_xor),
};

static Object *binary(int arg, Object *a, Object *b)
{
    if (arg == BINARY_SUBSCR)
        return object_getitem(a, b);
    if (arg >= BINARY_OPS)
        return inplace_op(a, b, slots[arg - BINARY_OPS], binary_op_symbol(arg));
    return binary_op(a, b, slots[arg], binary_op_symbol(arg));
}

/* Write "NameError: name 'x' is not defined". */
static void name_error(Object *name)
{
    int64_t len;
    char *text = str_as_utf8(name, &len, false);
    err_format("NameError: name '%s' is not defined", text);
    free(text);
}

static Object *load_name(Eval *ev, Object *name)
{
    Object *v;
    if (dict_getitem_ref(ev->globals, name, &v) < 0)
        return NULL;
    if (v)
        return v;
    int64_t len;
    char *text = str_as_utf8(name, &len, false);
    v = load_builtin(text);
    free(text);
    if (!v) {
        name_error(name);
        return NULL;
    }
    return incref(v);
}

static bool delete_name(Eval *ev, Object *name)
{
    Object *v;
    int found = dict_getitem_ref(ev->globals, name, &v);
    if (found <= 0) {
        if (found == 0)
            name_error(name);
        return false;
    }
    decref(v);
    return object_delitem(ev->globals, name) == 0;
}

/* Put v in place of the n values on top, giving those back. */
#define REPLACE(n, v)                              \
    do {                                           \
        Object *result = (v);                      \
        for (int k = (n); k > 0; k--)              \
            decref(*--sp);                         \
        if (!result)                               \
            goto error;                            \
        *sp++ = result;                            \
    } while (0)

bool vm_run(Eval *ev, const Code *c, VmHook hook, void *hook_ctx)
{
    Object **stack = malloc(sizeof *stack * (size_t)(c->stacksize + 1));
    if (!stack) {
        perror("minipy");
        exit(2);
    }
    Object **sp = stack;                    /* where the next push goes */
    const CodeUnit *next = c->units;        /* the next unit to run */
    Object *a, *b, *v;
    int r;

    for (;;) {
        if (hook)
            hook(hook_ctx, ev, c, (int)(next - c->units), stack, (int)(sp - stack));
        int op = next->op, arg = next->arg;
        next++;
    dispatch:
        switch (op) {
        case EXTENDED_ARG:                  /* more bytes of the argument follow */
            op = next->op;
            arg = arg << 8 | next->arg;
            next++;
            goto dispatch;
        case NOP:
            break;
        case RESUME:
            if (gc_scheduled)
                gc_collect_scheduled();
            break;

        /* Moving values. */
        case LOAD_CONST:
            *sp++ = incref(c->consts[arg]);
            break;
        case POP_TOP:
            decref(*--sp);
            break;
        case PUSH_NULL:
            *sp++ = NULL;
            break;
        case COPY:
            v = sp[-arg];
            *sp++ = incref(v);
            break;
        case SWAP:
            v = sp[-1];
            sp[-1] = sp[-arg];
            sp[-arg] = v;
            break;

        /* Names. */
        case LOAD_NAME:
            v = load_name(ev, c->names[arg]);
            if (!v)
                goto error;
            *sp++ = v;
            break;
        case STORE_NAME:
            v = *--sp;
            r = dict_setitem(ev->globals, c->names[arg], v);
            decref(v);                      /* the dict has its own reference */
            if (r < 0)
                goto error;
            break;
        case DELETE_NAME:
            if (!delete_name(ev, c->names[arg]))
                goto error;
            break;
        case IMPORT_NAME: {
            int64_t len;
            char *name = str_as_utf8(c->names[arg >> 2], &len, false);
            v = import(name);
            free(name);
            REPLACE(2, incref(v));
            break;
        }
        case LOAD_ATTR: {
            int64_t len;
            char *name = str_as_utf8(c->names[arg >> 1], &len, false);
            a = sp[-1];
            v = attribute(a, name, arg & ATTR_METHOD);
            free(name);
            if (!v)
                goto error;
            sp[-1] = incref(v);
            if (!(arg & ATTR_METHOD)) {
                decref(a);
            } else if (a->type == &Module_Type) {
                decref(a);                  /* a function: it has no self */
                *sp++ = NULL;
            } else {
                *sp++ = a;                  /* a method: the object is its self */
            }
            break;
        }

        /* Operators: what they do is up to the operands' types. */
        case BINARY_OP:
            REPLACE(2, binary(arg, sp[-2], sp[-1]));
            break;
        case UNARY_NEGATIVE:
            REPLACE(1, unary_op(sp[-1], NB_SLOT(nb_negative), "-"));
            break;
        case UNARY_INVERT:
            REPLACE(1, unary_op(sp[-1], NB_SLOT(nb_invert), "~"));
            break;
        case COMPARE_OP:
            REPLACE(2, rich_compare(sp[-2], sp[-1], (CmpOp)(arg >> 5)));
            break;
        case IS_OP:
            REPLACE(2, bool_from((sp[-2] == sp[-1]) != arg));
            break;
        case CONTAINS_OP:
            r = object_contains(sp[-1], sp[-2]);
            REPLACE(2, r < 0 ? NULL : bool_from(r != arg));
            break;
        case TO_BOOL:
            r = is_true(sp[-1]);
            REPLACE(1, r < 0 ? NULL : bool_from(r));
            break;
        case UNARY_NOT:                     /* after TO_BOOL: True or False */
            REPLACE(1, bool_from(sp[-1] == False));
            break;

        /* Containers. Building one takes over the items' references. */
        case BUILD_LIST:
            sp -= arg;
            v = list_from(sp, arg);
            *sp++ = v;
            break;
        case BUILD_TUPLE:
            sp -= arg;
            v = tuple_from(sp, arg);
            *sp++ = v;
            break;
        case BUILD_MAP:
            sp -= 2 * arg;
            v = dict_from(sp, arg);
            if (!v)
                goto error;
            *sp++ = v;
            break;
        case LIST_APPEND:
            v = list_append(sp[-1 - arg], sp[-1]);
            decref(v);                      /* None */
            decref(*--sp);
            break;
        case MAP_ADD:
            r = dict_setitem(sp[-2 - arg], sp[-2], sp[-1]);
            decref(*--sp);
            decref(*--sp);
            if (r < 0)
                goto error;
            break;
        case DICT_UPDATE: {
            int64_t pos = 0;
            r = 0;
            while (r == 0 && dict_next(sp[-1], &pos, &a, &b))
                r = dict_setitem(sp[-1 - arg], a, b);
            decref(*--sp);
            if (r < 0)
                goto error;
            break;
        }
        case CALL_INTRINSIC_1:
            if (arg == INTRINSIC_UNARY_POSITIVE) {
                REPLACE(1, unary_op(sp[-1], NB_SLOT(nb_positive), "+"));
            } else {                        /* INTRINSIC_LIST_TO_TUPLE */
                int64_t n;
                Object **items = items_of(sp[-1], &n);
                for (int64_t i = 0; i < n; i++)
                    incref(items[i]);
                REPLACE(1, tuple_from(items, n));
            }
            break;
        case STORE_SUBSCR:                  /* value, container, key */
            r = object_setitem(sp[-2], sp[-1], sp[-3]);
            for (int i = 0; i < 3; i++)
                decref(*--sp);
            if (r < 0)
                goto error;
            break;
        case DELETE_SUBSCR:
            r = object_delitem(sp[-2], sp[-1]);
            decref(*--sp);
            decref(*--sp);
            if (r < 0)
                goto error;
            break;

        /* Control: all a jump does is change which unit is next. */
        case JUMP_FORWARD:
            next += arg;
            break;
        case JUMP_BACKWARD:
            next -= arg;
            if (gc_scheduled)
                gc_collect_scheduled();
            break;
        case POP_JUMP_IF_FALSE:
            v = *--sp;                      /* True or False, both immortal */
            if (v == False)
                next += arg;
            break;
        case POP_JUMP_IF_TRUE:
            v = *--sp;
            if (v == True)
                next += arg;
            break;
        case CALL: {
            /* callable, self or NULL, then arg arguments. A self is one
               more argument, in front of them. */
            Object **args = sp - arg;
            int n = arg;
            if (args[-1]) {
                args--;
                n++;
            }
            v = call(ev, sp[-2 - arg], args, n);
            for (int i = 0; i < arg; i++)
                decref(*--sp);
            a = *--sp;
            if (a)
                decref(a);
            decref(*--sp);
            if (!v)
                goto error;
            *sp++ = v;
            if (gc_scheduled)
                gc_collect_scheduled();
            break;
        }
        case RETURN_VALUE:
            decref(*--sp);                  /* a module's None: nobody wants it */
            free(stack);
            return true;
        default:
            err_format("SystemError: unknown opcode %d", op);
            goto error;
        }
    }

error:
    /* The unit just run says where in the source it failed. The values
       still on the stack are given back. */
    eval_fail(ev, c->positions[next - 1 - c->units]);
    while (sp > stack)
        if (*--sp)
            decref(*sp);
    free(stack);
    return false;
}

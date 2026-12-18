/* The tree walker: run a syntax tree by walking it.
 *
 * Programs run as bytecode now (vm.h). The walker is still here for the
 * traces of the earlier lessons, and to compare the two (--walk); what
 * they share, the checks before a program runs and the functions it can
 * call, is declared at the end.
 *
 * Every value is an object (object.h): an int, a float, a str, a list, a
 * tuple, a bool, None, NotImplemented or a type. eval() returns a new reference, which the
 * caller must give back with decref() when it is done with the value.
 * What an operator does is up to the operands' types: the evaluator hands
 * the operands to binary_op(), rich_compare() or is_true(). The variables
 * are entries in a dict object, globals, whose keys are str objects made
 * once per name (Eval.names). Before
 * anything runs, eval_check() rejects the parts of the tree the evaluator
 * cannot run yet, the way CPython compiles a whole file before running any
 * of it.
 */
#ifndef MINIPY_EVAL_H
#define MINIPY_EVAL_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "ast.h"
#include "object.h"

/* What the evaluator just did, for --trace-eval. */
typedef enum {
    ESTEP_VALUE,    /* an expression has its value: expr, value */
    ESTEP_STORE,    /* a name was assigned: name, value. old is the value it
                       had, or NULL; its reference has been given back, so
                       it may be freed: compare it, never read it. At the
                       end each variable is released: value is NULL. */
    ESTEP_PRINT,    /* print() wrote a line: text */
    ESTEP_BRANCH,   /* if or while chose: stmt, value (the test) */
    ESTEP_ERROR,    /* the program stopped with an error */
    ESTEP_CALL,     /* exec_stmt() or eval() was entered: stmt or expr */
    ESTEP_RETURN    /* ... and returns: stmt or expr */
} EStepKind;

typedef struct Eval Eval;

typedef struct {
    EStepKind kind;
    const Stmt *stmt;
    const Expr *expr;
    Object *value;              /* borrowed: the step does not own it */
    Object *old;
    const char *name;
    const char *text;
} EStep;

typedef void (*EvalHook)(void *ctx, const Eval *ev, const EStep *step);

/* A name the program uses, and the str object that is its key in the
   globals dict. eval_check() makes one str per distinct name, before the
   program runs, as CPython's compiler puts each name once in the code
   object's co_names; every use of the name then reaches the dict with
   that same object, so the dict's search finds it by identity. */
typedef struct {
    const char *name;
    Object *key;                /* a str; the table owns a reference */
} EName;

struct Eval {
    FILE *out;                  /* where print() writes; NULL: nowhere */
    Object *globals;            /* a dict: name (str) -> value */
    EName *names;
    int nnames, names_cap;
    const char *error;          /* set once; evaluation stops */
    char error_buf[400];
    int error_line, error_col;
    bool trace_globals;         /* let dict_hook see the globals dict's steps */
    bool ending;                /* eval_free() is letting go of the variables */
    bool imports[2];            /* eval_check() met an import gc, sys */
    bool imported[2];           /* an import gc, sys has run */
    EvalHook hook;              /* optional, for --trace-eval */
    void *hook_ctx;
};

void eval_init(Eval *ev, FILE *out);
bool eval_check(Eval *ev, const Module *m);     /* false, with ev->error set */
bool eval_module(Eval *ev, const Module *m);    /* false on a runtime error */
void eval_free(Eval *ev);    /* releases the variables' references */
void eval_clear_interned(void); /* frees the names, after the last collection */

/* A function of gc's or sys's, with the number of arguments it takes. */
typedef struct {
    const char *module, *name;
    int min_args, max_args;
} ModuleFunction;

#define NMODULE_FUNCTIONS 11
extern const ModuleFunction module_functions[NMODULE_FUNCTIONS];

/* What both ways to run a program call, on arguments already evaluated.
   Each returns a new reference, or NULL with the error set for err_take().
   The arguments stay the caller's, except eval_print()'s when it is given
   a node. eval_builtin() returns a borrowed reference, or NULL for a name
   that is not a builtin type or NotImplemented. */
Object *eval_builtin(const char *name);
Object *eval_print(Eval *ev, const Expr *call, Object **values, int nvalues);
Object *eval_call_one(const char *name, Object *a);     /* len, str, repr, hash */
Object *eval_list_method(Object *list, const char *name, Object **args, int n);
Object *eval_module_function(const ModuleFunction *mf, Object **args, int n);
void eval_fail(Eval *ev, Pos pos);      /* report the error that is set, here */

/* The variables, for the tracers: in the order the dict keeps them (first
   assignment, a deleted one moving to the end if assigned again). *pos
   starts at 0; name and value are borrowed. */
bool eval_next_var(const Eval *ev, int64_t *pos, const char **name, Object **value);
bool eval_had_vars(const Eval *ev);     /* whether any was ever assigned */

#endif

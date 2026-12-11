/* The abstract syntax tree.
 *
 * Node kinds, field names and operator names are CPython's, from
 * Parser/Python.asdl, so that `minipy --ast` can be diffed against
 * `ast.dump()`. Like CPython's generated Include/internal/pycore_ast.h, a
 * node is a tagged union: a kind, then a union with one struct per kind,
 * then the node's position in the source.
 */
#ifndef MINIPY_AST_H
#define MINIPY_AST_H

#include <stdio.h>

typedef enum { Add, Sub, Mult, MatMult, Div, Mod, Pow, LShift, RShift,
               BitOr, BitXor, BitAnd, FloorDiv } Operator;
typedef enum { Invert, Not, UAdd, USub } UnaryOperator;
typedef enum { And, Or } BoolOperator;
typedef enum { Eq, NotEq, Lt, LtE, Gt, GtE, Is, IsNot, In, NotIn } CmpOperator;
typedef enum { Load, Store, Del } ExprContext;

typedef struct Expr Expr;
typedef struct Keyword Keyword;

typedef struct { int n; Expr **items; } ExprList;
typedef struct { int n; Keyword **items; } KeywordList;
typedef struct { int n; CmpOperator *items; } CmpOpList;

/* Where a node starts and ends: 1-based lines, 0-based byte columns. */
typedef struct { int lineno, col_offset, end_lineno, end_col_offset; } Pos;

/* A Constant's value. minipy has no objects yet, so an int keeps its
   digits as text, a float is a C double and a string its UTF-8 bytes. */
typedef enum { CONST_INT, CONST_FLOAT, CONST_STR, CONST_TRUE, CONST_FALSE,
               CONST_NONE, CONST_ELLIPSIS } ConstKind;

typedef enum {
    BoolOp_kind, BinOp_kind, UnaryOp_kind, IfExp_kind, Dict_kind, Set_kind,
    Compare_kind, Call_kind, Constant_kind, Attribute_kind, Subscript_kind,
    Name_kind, List_kind, Tuple_kind, Slice_kind
} ExprKind;

struct Expr {
    ExprKind kind;
    union {
        struct { BoolOperator op; ExprList values; } BoolOp;
        struct { Expr *left; Operator op; Expr *right; } BinOp;
        struct { UnaryOperator op; Expr *operand; } UnaryOp;
        struct { Expr *test, *body, *orelse; } IfExp;
        struct { ExprList keys, values; } Dict;
        struct { ExprList elts; } Set;
        struct { Expr *left; CmpOpList ops; ExprList comparators; } Compare;
        struct { Expr *func; ExprList args; KeywordList keywords; } Call;
        struct { ConstKind kind; const char *s; int len; double f; } Constant;
        struct { Expr *value; const char *attr; ExprContext ctx; } Attribute;
        struct { Expr *value, *slice; ExprContext ctx; } Subscript;
        struct { const char *id; ExprContext ctx;
                 int ix; } Name;    /* the evaluator's: 1 + the name's number in
                                       Eval.names once eval_check() has seen it */
        struct { ExprList elts; ExprContext ctx; } List;
        struct { ExprList elts; ExprContext ctx; } Tuple;
        struct { Expr *lower, *upper, *step; } Slice;     /* each may be NULL */
    } v;
    Pos pos;
};

/* f(x, y=1): a keyword argument. */
struct Keyword {
    const char *arg;
    Expr *value;
    Pos pos;
};

typedef struct Stmt Stmt;
typedef struct { int n; Stmt **items; } StmtList;

/* def f(a, b=1): a parameter, and the parameter list. defaults holds the
   default values of the last parameters, as in CPython. */
typedef struct { const char *arg; Pos pos; } Arg;
typedef struct { int n; Arg **items; } ArgList;
typedef struct { ArgList args; ExprList defaults; } Arguments;

/* import gc: a name to import, CPython's alias node without asname. */
typedef struct { const char *name; Pos pos; } Alias;
typedef struct { int n; Alias **items; } AliasList;

typedef enum {
    FunctionDef_kind, Return_kind, Assign_kind, AugAssign_kind, While_kind,
    If_kind, Expr_kind, Pass_kind, Break_kind, Continue_kind, Delete_kind,
    Import_kind
} StmtKind;

struct Stmt {
    StmtKind kind;
    union {
        struct { const char *name; Arguments *args; StmtList body; } FunctionDef;
        struct { Expr *value; } Return;                     /* value may be NULL */
        struct { ExprList targets; Expr *value; } Assign;   /* a = b = value */
        struct { ExprList targets; } Delete;                /* del a, b[0] */
        struct { Expr *target; Operator op; Expr *value; } AugAssign;
        struct { Expr *test; StmtList body, orelse; } While;
        struct { Expr *test; StmtList body, orelse; } If;   /* elif: an If in orelse */
        struct { Expr *value; } Expr;
        struct { AliasList names; } Import;                 /* import gc, sys */
    } v;                                    /* Pass, Break, Continue: nothing */
    Pos pos;
};

typedef struct { StmtList body; } Module;

const char *operator_name(Operator op);         /* "Add" */
const char *operator_symbol(Operator op);       /* "+" */
const char *unary_operator_name(UnaryOperator op);
const char *cmp_operator_name(CmpOperator op);
const char *expr_kind_name(ExprKind kind);      /* "BinOp" */
const char *stmt_kind_name(StmtKind kind);      /* "If" */

/* Print the tree as Python's ast.dump(tree, indent=2) prints it, and with
   attributes set, as ast.dump(tree, indent=2, include_attributes=True). */
void ast_dump(FILE *out, const Module *m, int attributes);

#endif

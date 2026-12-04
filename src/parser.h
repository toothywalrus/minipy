/* The parser: tokens in, an abstract syntax tree out.
 *
 * Recursive descent: one C function per kind of construct, each reading
 * the tokens it needs and returning a node. Binary operators are parsed by
 * precedence climbing, in binary(). Every node lives in the parser's arena.
 */
#ifndef MINIPY_PARSER_H
#define MINIPY_PARSER_H

#include <stdbool.h>
#include "arena.h"
#include "ast.h"
#include "tokenizer.h"

#define MAX_PARSE_DEPTH 1000    /* nested operators or elifs, before giving up */

/* What the parser just did, for --trace-expr, --trace-stmt and
   --trace-decide. */
typedef enum {
    PSTEP_ENTER,    /* binary(min) was called */
    PSTEP_OPERAND,  /* an operand is ready: a name, a number, a call... */
    PSTEP_LOOK,     /* looked at the token after an operand */
    PSTEP_BUILD,    /* built a BinOp or UnaryOp from the parts */
    PSTEP_RETURN,   /* binary(min) returns */
    PSTEP_ERROR,
    PSTEP_RULE,     /* a statement function was called: rule */
    PSTEP_LAYOUT,   /* consumed a NEWLINE, INDENT or DEDENT: token */
    PSTEP_STMT,     /* built a statement: stmt */
    PSTEP_RULE_END, /* the statement function rule returns */
    PSTEP_DECIDE    /* chose one way on: rule, choice */
} PStepKind;

typedef struct Parser Parser;

typedef struct {
    PStepKind kind;
    int min_prec;       /* ENTER, LOOK, RETURN: the min_prec of this call */
    int prec;           /* LOOK: the operator's precedence, 0 if none */
    Expr *node;         /* OPERAND, BUILD, RETURN */
    const char *rule;   /* RULE, RULE_END, DECIDE: the function's name */
    const char *choice; /* DECIDE: what it chose, having looked at the
                           current token, and the next one if peeked */
    bool peeked;        /* DECIDE */
    Token token;        /* LAYOUT */
    Stmt *stmt;         /* STMT */
} PStep;

typedef void (*ParseHook)(void *ctx, const Parser *p, const PStep *step);

struct Parser {
    Tokenizer *t;
    Token tok;              /* the current token */
    Token ahead;            /* the one after it, once peek() has read it */
    bool has_ahead;
    Token last;             /* the last token read from the tokenizer */
    int tokens_read;        /* how many, for the traces */
    int end_line, end_col;  /* where the last token consumed ends */
    Arena *arena;
    int depth;              /* nested expression calls */
    int elifs;              /* nested elif clauses */

    const char *error;      /* set once; parsing stops */
    char error_buf[200];
    int error_line, error_col;

    ParseHook hook;         /* optional, for the --trace-* modes */
    void *hook_ctx;
};

void parser_init(Parser *p, Tokenizer *t, Arena *arena);
Module *parse_module(Parser *p);    /* NULL on error, with p->error set */

/* Operator precedences, from loosest to tightest, for binary(). */
enum { PREC_BITOR = 1, PREC_BITXOR, PREC_BITAND, PREC_SHIFT, PREC_SUM,
       PREC_TERM, PREC_UNARY, PREC_POWER };

#endif

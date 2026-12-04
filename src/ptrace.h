/* --trace-expr: the expression parser's steps as JSON, one frame per step,
 * in the shape of the course's "pyc-ast" step-through widget: the tokens
 * (those consumed, and the current one), the calls of binary() that are
 * running, and the trees built so far that no parent has taken yet.
 */
#ifndef MINIPY_PTRACE_H
#define MINIPY_PTRACE_H

#include <stdbool.h>
#include <stdio.h>
#include "parser.h"

#define PTRACE_MAX 256

typedef struct {
    FILE *out;
    Token *tokens;              /* every token of the input, read up front */
    int ntokens;
    int calls[PTRACE_MAX];      /* min_prec of each running binary() */
    int ncalls;
    const Expr *forest[PTRACE_MAX];
    int nforest;
    int frames;
} PTrace;

void ptrace_begin(PTrace *tr, FILE *out, const char *src, int len, bool implicit_newline);
void ptrace_step(void *ctx, const Parser *p, const PStep *step);
void ptrace_end(PTrace *tr);

#endif

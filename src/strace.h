/* --trace-stmt: the statement parser's steps as JSON, one frame per step,
 * in the shape of the course's "pyc-ast" step-through widget: the source
 * lines with their NEWLINE, INDENT and DEDENT tokens (those consumed, and
 * the current one), the statement functions that are running, and the
 * statements built so far that no block has taken yet. Expressions are
 * leaves, labelled with their source text.
 */
#ifndef MINIPY_STRACE_H
#define MINIPY_STRACE_H

#include <stdbool.h>
#include <stdio.h>
#include "parser.h"

#define STRACE_MAX 256

typedef struct {
    FILE *out;
    const char *src;
    Token *tokens;              /* every token of the input, read up front */
    int ntokens;
    int nlines;                 /* physical lines, plus one for the end */
    const char *calls[STRACE_MAX];
    int ncalls;
    const Stmt *forest[STRACE_MAX];
    int nforest;
    int frames;
} STrace;

void strace_begin(STrace *tr, FILE *out, const char *src, int len, bool implicit_newline);
void strace_step(void *ctx, const Parser *p, const PStep *step);
void strace_end(STrace *tr);

#endif

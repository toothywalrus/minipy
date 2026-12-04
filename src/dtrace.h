/* --decisions and --trace-decide: the choices the parser makes about what
 * comes next (in statement(), simple_stmt(), atom(), primary() and
 * arguments()), with the tokens each choice looked at. --decisions prints
 * one line per choice; --trace-decide writes JSON, one frame per choice,
 * in the shape of the course's "board" step-through widget. minipy reads
 * each token once and never goes back, so a choice can only depend on the
 * current token, and on the next one where the parser peeks.
 */
#ifndef MINIPY_DTRACE_H
#define MINIPY_DTRACE_H

#include <stdbool.h>
#include <stdio.h>
#include "parser.h"

#define DTRACE_MAX 1024

typedef struct {
    int token;                  /* index of the current token */
    bool peeked;                /* looked at the token after it too */
    const char *rule, *choice;
} Decision;

typedef struct {
    FILE *out;
    bool json;
    Token *tokens;              /* every token of the input, read up front */
    int ntokens;
    Decision decisions[DTRACE_MAX];   /* the first DTRACE_MAX, for the JSON */
    int ndecisions;
    int choices;                /* all of them */
    int peeks;                  /* choices that looked at a second token */
    int frames;
} DTrace;

void dtrace_begin(DTrace *tr, FILE *out, bool json, const char *src, int len,
                  bool implicit_newline);
void dtrace_step(void *ctx, const Parser *p, const PStep *step);
void dtrace_end(DTrace *tr, const Parser *p);

#endif

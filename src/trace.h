/* --trace: the tokenizer's steps as JSON, one frame per step, in the shape
 * of the course's step-through figures (the "board" widget): each frame is
 * a caption and blocks showing the source with the current position, the
 * indentation stack, the open brackets and the tokens so far.
 */
#ifndef MINIPY_TRACE_H
#define MINIPY_TRACE_H

#include <stdio.h>
#include "tokenizer.h"

typedef struct {
    FILE *out;
    const char *src;
    int src_len;
    const char **lines;     /* start of each source line */
    int *line_lens;         /* without the '\n' */
    int nlines;
    Token *tokens;          /* every token so far */
    int ntokens, cap;
    int frames;
} Trace;

void trace_begin(Trace *tr, FILE *out, const char *src, int len);
void trace_step(void *ctx, const Tokenizer *t, const Step *step);
void trace_end(Trace *tr);

/* A JSON string literal for len bytes of s; ptrace.c uses it too. */
void json_str(FILE *out, const char *s, int len);

#endif

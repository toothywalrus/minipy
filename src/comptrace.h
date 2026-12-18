/* --trace-compile: the instructions the compiler writes, one by one, as
   JSON for the course's figures. */
#ifndef MINIPY_COMPTRACE_H
#define MINIPY_COMPTRACE_H

#include <stdio.h>
#include "compile.h"

typedef struct {
    FILE *out;
    int steps;
} CompileTrace;

void compile_trace_begin(CompileTrace *t, FILE *out, const char *src);
void compile_trace_step(void *ctx, const Code *c, const CompileStep *step);
void compile_trace_end(CompileTrace *t);

#endif

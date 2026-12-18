/* --trace-vm: what each instruction finds on the stack and in the
   variables, as JSON for the course's figures. */
#ifndef MINIPY_VTRACE_H
#define MINIPY_VTRACE_H

#include <stdio.h>
#include "code.h"
#include "vm.h"

typedef struct {
    FILE *out;
    const Code *code;
    int steps;
} VTrace;

void vtrace_begin(VTrace *t, FILE *out, const char *src, const Code *code);
void vtrace_step(void *ctx, const Eval *ev, const Code *c, int unit, Object *const *stack,
                 int depth);
void vtrace_end(VTrace *t, const Eval *ev);

#endif

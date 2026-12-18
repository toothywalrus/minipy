/* The evaluation loop: run a code object.
 *
 * A stack of values, an index into the code units, and a switch with one
 * case for each opcode. Every reference on the stack is owned by it.
 */
#ifndef MINIPY_VM_H
#define MINIPY_VM_H

#include "code.h"
#include "eval.h"

/* Called before each instruction, for --trace-vm: the index of its first
   unit, and the stack, bottom first. An item may be NULL. */
typedef void (*VmHook)(void *ctx, const Eval *ev, const Code *c, int unit,
                       Object *const *stack, int depth);

/* Run the code with ev's globals and output. On an error it returns false
   with ev->error set, as eval_module() does. */
bool vm_run(Eval *ev, const Code *c, VmHook hook, void *hook_ctx);

#endif

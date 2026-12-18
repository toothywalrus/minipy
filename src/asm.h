/* The assembler: a program written as a list of instructions.
 *
 *         LOAD_CONST  3           # a constant: an int, 'text', None...
 *         STORE_NAME  x
 * again:  LOAD_NAME   x           # a label
 *         LOAD_CONST  0
 *         COMPARE_OP  >
 *         POP_JUMP_IF_FALSE done
 *         ...
 *
 * An argument is written as what it means, and the assembler finds the
 * number: the constant's or name's index, the operator's number, the
 * jump's distance.
 */
#ifndef MINIPY_ASM_H
#define MINIPY_ASM_H

#include "code.h"

/* Assemble the text into an empty code object. On failure it returns false
   with *error set to a message and *line to the line. */
bool asm_text(Code *c, const char *src, const char **error, int *line);

#endif

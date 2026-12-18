/* A code object: the instructions of a program, and what they refer to.
 *
 * Instructions are written one at a time to an InstrSeq, a list in which a
 * jump names a label. assemble() turns the list into code units, two bytes
 * each, in which a jump says how far to go.
 */
#ifndef MINIPY_CODE_H
#define MINIPY_CODE_H

#include <stdint.h>
#include <stdio.h>
#include "ast.h"
#include "object.h"

/* An instruction as it is kept: its opcode in one byte and its argument in
   the next. An argument over 255 has its high bytes in EXTENDED_ARGs in
   front. */
typedef struct { uint8_t op, arg; } CodeUnit;

typedef struct {
    CodeUnit *units;
    Pos *positions;             /* of each unit: the source it comes from */
    int *depths;                /* the stack's depth before each unit; -1
                                   for one that no path reaches */
    int nunits;
    Object **consts;            /* each distinct constant once */
    int nconsts, consts_cap;
    Object **names;             /* the same for names: interned strs */
    int nnames, names_cap;
    int stacksize;              /* the deepest the stack gets */
} Code;

/* An instruction before assembly. A jump's arg is a label's number. */
typedef struct { int op, arg; Pos pos; } Instr;

typedef struct {
    Instr *items;
    int n, cap;
    int *labels;                /* label -> index of the instruction it marks */
    int nlabels, labels_cap;
} InstrSeq;

void code_init(Code *c);
void code_free(Code *c);
int code_const(Code *c, Object *value);     /* its index; takes the reference */
int code_name(Code *c, const char *name);

#define NO_LOCATION ((Pos){ -1, -1, -1, -1 })   /* belongs to no source text */

void seq_free(InstrSeq *s);
void seq_emit(InstrSeq *s, int op, int arg, Pos pos);
int seq_new_label(InstrSeq *s);
void seq_use_label(InstrSeq *s, int label);     /* it marks the next instruction */

/* Fill in the code object's units from the list. On failure (the stack
   would underflow, or hold two different depths at one instruction) it
   returns false with *error set to a message and *line to a line. */
bool assemble(Code *c, InstrSeq *s, const char **error, int *line);

/* The unit at index i with its EXTENDED_ARGs: the whole argument in *arg,
   returning the index of the next instruction. */
int code_decode(const Code *c, int i, int *op, int *arg);

/* What an argument means, the text dis puts in parentheses. */
void code_describe_arg(const Code *c, int i, int op, int arg, char *buf, size_t size);

void code_dis(FILE *out, const Code *c);    /* a listing, as dis prints one */

#endif

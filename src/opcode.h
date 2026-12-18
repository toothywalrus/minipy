/* The instructions.
 *
 * Names and numbers are CPython 3.15's (Include/opcode_ids.h), so that a
 * listing of minipy's can be compared with one of dis's, and so is each
 * instruction's effect on the value stack. minipy has 36 of the opcodes
 * CPython has.
 */
#ifndef MINIPY_OPCODE_H
#define MINIPY_OPCODE_H

/* What an instruction's argument means: nothing, a plain number, an index
   into the constants or the names, an operator's number, or how many units
   to jump. */
typedef enum { ARG_NONE, ARG_NUMBER, ARG_CONST, ARG_NAME, ARG_BINARY_OP,
               ARG_COMPARE_OP, ARG_JUMP } ArgKind;

/* name, number, argument, values popped, values pushed. A count of -1
   depends on the argument: opcode_stack_effect() works it out. */
#define OPCODES(X)                                                        \
    X(DELETE_SUBSCR, 8, ARG_NONE, 2, 0)      /* del a[k] */               \
    X(NOP, 25, ARG_NONE, 0, 0)                                            \
    X(POP_TOP, 29, ARG_NONE, 1, 0)                                        \
    X(PUSH_NULL, 31, ARG_NONE, 0, 1)         /* a call's empty self */    \
    X(RETURN_VALUE, 33, ARG_NONE, 1, 1)      /* pushed for the caller */  \
    X(STORE_SUBSCR, 36, ARG_NONE, 3, 0)      /* a[k] = v: v, a, k */      \
    X(TO_BOOL, 37, ARG_NONE, 1, 1)                                        \
    X(UNARY_INVERT, 38, ARG_NONE, 1, 1)                                   \
    X(UNARY_NEGATIVE, 39, ARG_NONE, 1, 1)                                 \
    X(UNARY_NOT, 40, ARG_NONE, 1, 1)                                      \
    X(BINARY_OP, 42, ARG_BINARY_OP, 2, 1)                                 \
    X(BUILD_LIST, 44, ARG_NUMBER, -1, 1)                                  \
    X(BUILD_MAP, 45, ARG_NUMBER, -1, 1)      /* k1, v1, k2, v2... */      \
    X(BUILD_TUPLE, 49, ARG_NUMBER, -1, 1)                                 \
    X(CALL, 50, ARG_NUMBER, -1, 1)           /* function, self, args */   \
    X(CALL_INTRINSIC_1, 51, ARG_NUMBER, 1, 1)                             \
    X(COMPARE_OP, 54, ARG_COMPARE_OP, 2, 1)                               \
    X(CONTAINS_OP, 55, ARG_NUMBER, 2, 1)     /* 1: not in */              \
    X(COPY, 57, ARG_NUMBER, 0, 1)            /* the value n from the top */ \
    X(DELETE_NAME, 63, ARG_NAME, 0, 0)                                    \
    X(DICT_UPDATE, 65, ARG_NUMBER, 1, 0)                                  \
    X(EXTENDED_ARG, 67, ARG_NUMBER, 0, 0)                                 \
    X(IMPORT_NAME, 72, ARG_NAME, 2, 1)                                    \
    X(IS_OP, 73, ARG_NUMBER, 2, 1)           /* 1: is not */              \
    X(JUMP_BACKWARD, 74, ARG_JUMP, 0, 0)                                  \
    X(JUMP_FORWARD, 76, ARG_JUMP, 0, 0)                                   \
    X(LIST_APPEND, 77, ARG_NUMBER, 1, 0)                                  \
    X(LOAD_ATTR, 79, ARG_NAME, 1, -1)                                     \
    X(LOAD_CONST, 81, ARG_CONST, 0, 1)                                    \
    X(LOAD_NAME, 92, ARG_NAME, 0, 1)                                      \
    X(MAP_ADD, 97, ARG_NUMBER, 2, 0)                                      \
    X(POP_JUMP_IF_FALSE, 99, ARG_JUMP, 1, 0)                              \
    X(POP_JUMP_IF_TRUE, 102, ARG_JUMP, 1, 0)                              \
    X(STORE_NAME, 115, ARG_NAME, 1, 0)                                    \
    X(SWAP, 116, ARG_NUMBER, 0, 0)           /* the top and the n-th */   \
    X(RESUME, 128, ARG_NUMBER, 0, 0)

enum {
#define X(name, number, arg, pops, pushes) name = number,
    OPCODES(X)
#undef X
    /* Instructions that exist only before assemble(), as in CPython: it
       turns a JUMP into one of the two directions, and the last two into
       COPY 1, TO_BOOL and a conditional jump. */
    JUMP = 257, JUMP_IF_FALSE = 258, JUMP_IF_TRUE = 259, JUMP_NO_INTERRUPT = 260
};

/* BINARY_OP's argument, in the order of CPython's NB_ADD... in
   Include/opcode.h: 13 operators, the same 13 in place, and a[k]. */
#define BINARY_OPS 13
#define BINARY_SUBSCR 26
/* LOAD_ATTR and IMPORT_NAME keep flags below the name's index. */
#define ATTR_METHOD 1           /* push the method and its self, for a CALL */
#define INTRINSIC_UNARY_POSITIVE 5
#define INTRINSIC_LIST_TO_TUPLE 6

const char *opcode_name(int op);            /* "LOAD_CONST", or NULL */
int opcode_from_name(const char *name, int len);        /* -1: none */
ArgKind opcode_arg(int op);
int opcode_stack_effect(int op, int arg);   /* pushed minus popped */
int opcode_needs(int op, int arg);          /* values it reads: the stack must
                                               hold at least this many */
const char *binary_op_symbol(int arg);      /* "+", "+=", "[]" */

/* COMPARE_OP's argument: CmpOp in bits 5 and up, and in the low four bits
   the outcomes that count as true, which CPython's specialized versions
   test (compare_masks in Python/codegen.c). */
int compare_arg(int cmp);
const char *compare_symbol(int arg);        /* "<" */

#endif

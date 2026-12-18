#include <stddef.h>
#include <string.h>

#include "object.h"
#include "opcode.h"

typedef struct { const char *name; ArgKind arg; int pops, pushes; } OpInfo;

static const OpInfo info[256] = {
#define X(name, number, arg, pops, pushes) [number] = { #name, arg, pops, pushes },
    OPCODES(X)
#undef X
};

const char *opcode_name(int op)
{
    switch (op) {
    case JUMP: return "JUMP";
    case JUMP_IF_FALSE: return "JUMP_IF_FALSE";
    case JUMP_IF_TRUE: return "JUMP_IF_TRUE";
    case JUMP_NO_INTERRUPT: return "JUMP_NO_INTERRUPT";
    }
    return op >= 0 && op < 256 ? info[op].name : NULL;
}

int opcode_from_name(const char *name, int len)
{
    for (int op = 0; op <= JUMP_NO_INTERRUPT; op++) {
        const char *s = opcode_name(op);
        if (s && strncmp(s, name, (size_t)len) == 0 && s[len] == '\0')
            return op;
    }
    return -1;
}

ArgKind opcode_arg(int op)
{
    return op >= 256 ? ARG_JUMP : info[op].arg;
}

int opcode_stack_effect(int op, int arg)
{
    switch (op) {
    case BUILD_LIST: case BUILD_TUPLE: return 1 - arg;
    case BUILD_MAP: return 1 - 2 * arg;
    case CALL: return -1 - arg;             /* function, self and arguments */
    case LOAD_ATTR: return arg & ATTR_METHOD;
    }
    return op >= 256 ? 0 : info[op].pushes - info[op].pops;
}

int opcode_needs(int op, int arg)
{
    switch (op) {
    case BUILD_LIST: case BUILD_TUPLE: case COPY: case SWAP: return arg;
    case BUILD_MAP: return 2 * arg;
    case CALL: return 2 + arg;
    /* The list or dict they add to is arg values below what they pop. */
    case LIST_APPEND: case DICT_UPDATE: return 1 + arg;
    case MAP_ADD: return 2 + arg;
    }
    return op >= 256 ? 0 : info[op].pops;
}

const char *binary_op_symbol(int arg)
{
    static const char *const symbols[] = {
        "+", "&", "//", "<<", "@", "*", "%", "|", "**", ">>", "-", "/", "^",
        "+=", "&=", "//=", "<<=", "@=", "*=", "%=", "|=", "**=", ">>=", "-=", "/=", "^=",
        "[]",
    };
    return arg >= 0 && arg <= BINARY_SUBSCR ? symbols[arg] : NULL;
}

int compare_arg(int cmp)
{
    enum { UNORDERED = 1, LESS = 2, GREATER = 4, EQUAL = 8 };
    static const int masks[] = {
        [CMP_LT] = LESS, [CMP_LE] = LESS | EQUAL, [CMP_EQ] = EQUAL,
        [CMP_NE] = UNORDERED | LESS | GREATER, [CMP_GT] = GREATER, [CMP_GE] = GREATER | EQUAL,
    };
    return cmp << 5 | masks[cmp];
}

const char *compare_symbol(int arg)
{
    static const char *const symbols[] = { [CMP_LT] = "<", [CMP_LE] = "<=", [CMP_EQ] = "==",
                                           [CMP_NE] = "!=", [CMP_GT] = ">", [CMP_GE] = ">=" };
    return (arg >> 5) >= 0 && (arg >> 5) <= 5 ? symbols[arg >> 5] : NULL;
}

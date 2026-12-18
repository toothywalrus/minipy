#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#include "asm.h"
#include "opcode.h"

typedef struct { char name[64]; int label; bool defined; } Label;

typedef struct {
    Code *code;
    InstrSeq seq;
    Label *labels;
    int nlabels, cap;
} Asm;

static int find_label(Asm *a, const char *name, int len, bool define)
{
    if (len >= (int)sizeof a->labels->name)
        return -1;
    int i = 0;
    while (i < a->nlabels && !(strncmp(a->labels[i].name, name, (size_t)len) == 0 &&
                               a->labels[i].name[len] == '\0'))
        i++;
    if (i == a->nlabels) {
        if (a->nlabels == a->cap) {
            a->cap = a->cap ? 2 * a->cap : 8;
            a->labels = realloc(a->labels, sizeof *a->labels * (size_t)a->cap);
            if (!a->labels) {
                perror("minipy");
                exit(2);
            }
        }
        a->labels[a->nlabels++] = (Label){ .label = seq_new_label(&a->seq) };
        memcpy(a->labels[i].name, name, (size_t)len);
    }
    if (define) {
        if (a->labels[i].defined)
            return -1;
        a->labels[i].defined = true;
        seq_use_label(&a->seq, a->labels[i].label);
    }
    return a->labels[i].label;
}

/* A constant: digits, 'text' without escapes, True, False or None. */
static Object *constant(const char *s, int len)
{
    if (len == 4 && strncmp(s, "None", 4) == 0)
        return incref(None);
    if (len == 4 && strncmp(s, "True", 4) == 0)
        return incref(True);
    if (len == 5 && strncmp(s, "False", 5) == 0)
        return incref(False);
    if (len >= 2 && s[0] == '\'' && s[len - 1] == '\'')
        return str_is_identifier_like(s + 1, len - 2) ? str_intern_utf8(s + 1, len - 2, false)
                                                      : str_from_utf8(s + 1, len - 2);
    for (int i = 0; i < len; i++)
        if (!isdigit((unsigned char)s[i]))
            return NULL;
    return len ? int_from_decimal(s, len) : NULL;
}

/* The argument written as s, or -1 if it does not fit the instruction. */
static int argument(Asm *a, int op, const char *s, int len)
{
    char word[128];
    if (len == 0 || len >= (int)sizeof word)
        return -1;
    memcpy(word, s, (size_t)len);
    word[len] = '\0';
    switch (opcode_arg(op)) {
    case ARG_NONE:
        return -1;
    case ARG_CONST: {
        Object *v = constant(s, len);
        return v ? code_const(a->code, v) : -1;
    }
    case ARG_NAME: {
        if (!str_is_identifier_like(s, len) || isdigit((unsigned char)s[0]))
            return -1;
        int i = code_name(a->code, word);
        return op == LOAD_ATTR ? i << 1 | ATTR_METHOD : op == IMPORT_NAME ? i << 2 : i;
    }
    case ARG_BINARY_OP:
        for (int i = 0; i <= BINARY_SUBSCR; i++)
            if (strcmp(binary_op_symbol(i), word) == 0)
                return i;
        return -1;
    case ARG_COMPARE_OP:
        for (int i = CMP_LT; i <= CMP_GE; i++)
            if (strcmp(compare_symbol(i << 5), word) == 0)
                return compare_arg(i);
        return -1;
    case ARG_JUMP:
        return find_label(a, s, len, false);
    case ARG_NUMBER:
        for (int i = 0; i < len; i++)
            if (!isdigit((unsigned char)s[i]))
                return -1;
        return len < 9 ? atoi(word) : -1;
    }
    return -1;
}

static const char *skip_blanks(const char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    return s;
}

/* One line: an optional label, then an optional instruction. */
static const char *asm_line(Asm *a, const char *s, int line)
{
    const char *start = s;
    s = skip_blanks(s);
    int len = (int)strcspn(s, " \t\n#:");
    if (s[len] == ':') {
        if (len == 0 || find_label(a, s, len, true) < 0)
            return "a label needs a name of its own";
        s = skip_blanks(s + len + 1);
        len = (int)strcspn(s, " \t\n#");
    }
    if (len == 0)
        return *s == '\n' || *s == '#' || !*s ? NULL : "not an instruction";
    const char *word = s;
    int op = opcode_from_name(s, len);
    if (op < 0 || op == EXTENDED_ARG)
        return op < 0 ? "no such instruction" : "the assembler adds EXTENDED_ARG itself";
    s = skip_blanks(s + len);
    /* The argument runs to the next blank, or to the closing quote. */
    const char *quote = *s == '\'' ? strpbrk(s + 1, "'\n") : NULL;
    int arglen = quote && *quote == '\'' ? (int)(quote - s) + 1 : (int)strcspn(s, " \t\n#");
    int arg = 0;
    if (opcode_arg(op) == ARG_NONE ? arglen != 0 : (arg = argument(a, op, s, arglen)) < 0)
        return opcode_arg(op) == ARG_NONE ? "this instruction takes no argument"
                                          : "not an argument for this instruction";
    const char *rest = skip_blanks(s + arglen);
    if (*rest && *rest != '\n' && *rest != '#')
        return "more than one argument";
    int col = (int)(word - start);
    seq_emit(&a->seq, op, arg, (Pos){ line, col, line, (int)(s - start) + arglen });
    return NULL;
}

bool asm_text(Code *c, const char *src, const char **error, int *line)
{
    Asm a = { .code = c };
    *error = NULL;
    *line = 0;
    while (*src && !*error) {
        *error = asm_line(&a, src, ++*line);
        src += strcspn(src, "\n");
        src += *src == '\n';
    }
    for (int i = 0; i < a.nlabels && !*error; i++)
        if (!a.labels[i].defined)
            *error = "a jump goes to a label that is nowhere";
    bool ok = !*error && assemble(c, &a.seq, error, line);
    seq_free(&a.seq);
    free(a.labels);
    return ok;
}

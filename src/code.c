#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "code.h"
#include "opcode.h"

static void *grow(void *p, int n, int *cap, size_t size)
{
    if (n < *cap)
        return p;
    *cap = *cap ? 2 * *cap : 16;
    p = realloc(p, size * (size_t)*cap);
    if (!p) {
        perror("minipy");
        exit(2);
    }
    return p;
}

static void *zeroed(int n, size_t size)
{
    void *p = calloc((size_t)(n ? n : 1), size);
    if (!p) {
        perror("minipy");
        exit(2);
    }
    return p;
}

void code_init(Code *c)
{
    memset(c, 0, sizeof *c);
}

void code_free(Code *c)
{
    for (int i = 0; i < c->nconsts; i++)
        decref(c->consts[i]);
    for (int i = 0; i < c->nnames; i++)
        decref(c->names[i]);
    free(c->consts);
    free(c->names);
    free(c->units);
    free(c->positions);
    free(c->depths);
    code_init(c);
}

/* Two constants are one if they have the same type and are equal: 1, 1.0
   and True are equal in Python, but a program that says 1.0 must not get
   an int. CPython's key for a constant is the pair (type, value) too
   (_PyCode_ConstantKey() in Objects/codeobject.c). */
static bool same_constant(Object *a, Object *b)
{
    if (a == b)
        return true;
    if (a->type != b->type)
        return false;
    Object *r = rich_compare(a, b, CMP_EQ);
    bool same = r == True;
    decref(r);
    return same;
}

int code_const(Code *c, Object *value)
{
    for (int i = 0; i < c->nconsts; i++)
        if (same_constant(c->consts[i], value)) {
            decref(value);
            return i;
        }
    c->consts = grow(c->consts, c->nconsts, &c->consts_cap, sizeof *c->consts);
    c->consts[c->nconsts] = value;
    return c->nconsts++;
}

int code_name(Code *c, const char *name)
{
    /* Interned: equal names are one object, so the search compares
       pointers. The str is the interpreter's own, so --refs does not count
       it among the program's objects. */
    int64_t created = objects_created;
    bool quiet = objects_quiet;
    objects_quiet = true;
    Object *s = str_intern_utf8(name, (int64_t)strlen(name), true);
    objects_quiet = quiet;
    objects_created = created;
    for (int i = 0; i < c->nnames; i++)
        if (c->names[i] == s) {
            decref(s);
            return i;
        }
    c->names = grow(c->names, c->nnames, &c->names_cap, sizeof *c->names);
    c->names[c->nnames] = s;
    return c->nnames++;
}

/* ------------------------------------------------ the list of instructions */

void seq_free(InstrSeq *s)
{
    free(s->items);
    free(s->labels);
    memset(s, 0, sizeof *s);
}

void seq_emit(InstrSeq *s, int op, int arg, Pos pos)
{
    s->items = grow(s->items, s->n, &s->cap, sizeof *s->items);
    s->items[s->n++] = (Instr){ op, arg, pos };
}

int seq_new_label(InstrSeq *s)
{
    s->labels = grow(s->labels, s->nlabels, &s->labels_cap, sizeof *s->labels);
    s->labels[s->nlabels] = -1;
    return s->nlabels++;
}

void seq_use_label(InstrSeq *s, int label)
{
    s->labels[label] = s->n;
}

/* ---------------------------------------------------------------- assembly */

static bool is_jump(int op)
{
    return opcode_arg(op) == ARG_JUMP;
}

/* Instructions after which the next one does not run. */
static bool ends_flow(int op)
{
    return op == JUMP || op == JUMP_NO_INTERRUPT || op == JUMP_FORWARD ||
           op == JUMP_BACKWARD || op == RETURN_VALUE;
}

/* Replace the instructions that exist only before assembly, and give each
   instruction without a position the one before it. */
static void lower(const InstrSeq *in, InstrSeq *out)
{
    int *at = zeroed(in->n + 1, sizeof *at);
    Pos pos = { 1, 0, 1, 0 };
    for (int i = 0; i < in->n; i++) {
        Instr ins = in->items[i];
        at[i] = out->n;
        if (ins.pos.lineno >= 0)
            pos = ins.pos;
        if (ins.op == JUMP_IF_FALSE || ins.op == JUMP_IF_TRUE) {
            seq_emit(out, COPY, 1, pos);
            seq_emit(out, TO_BOOL, 0, pos);
            seq_emit(out, ins.op == JUMP_IF_FALSE ? POP_JUMP_IF_FALSE : POP_JUMP_IF_TRUE,
                     ins.arg, pos);
        } else if (ins.op == JUMP || ins.op == JUMP_NO_INTERRUPT) {
            seq_emit(out, in->labels[ins.arg] > i ? JUMP_FORWARD : JUMP_BACKWARD, ins.arg, pos);
        } else {
            seq_emit(out, ins.op, ins.arg, pos);
        }
    }
    at[in->n] = out->n;
    for (int i = 0; i < in->nlabels; i++) {
        seq_new_label(out);
        out->labels[i] = at[in->labels[i]];
    }
    free(at);
}

/* The depth of the stack before each instruction, found by following every
   path from the first one, as CPython's calculate_stackdepth()
   (Python/flowgraph.c) does over its basic blocks. Two paths that meet must
   agree, or the machine could not know how many values are there. */
static bool stack_depths(const InstrSeq *s, int *depths, int *max, const char **error, int *line)
{
    int *todo = zeroed(s->n + 1, sizeof *todo), ntodo = 0;
    for (int i = 0; i < s->n; i++)
        depths[i] = -1;
    *max = 0;
    *error = NULL;
    if (s->n) {
        depths[0] = 0;
        todo[ntodo++] = 0;
    }
    while (ntodo && !*error) {
        int i = todo[--ntodo];
        const Instr *ins = &s->items[i];
        *line = ins->pos.lineno;
        if (depths[i] < opcode_needs(ins->op, ins->arg)) {
            *error = "not enough values on the stack";
            break;
        }
        int after = depths[i] + opcode_stack_effect(ins->op, ins->arg);
        if (after > *max)
            *max = after;
        int next[2], n = 0;
        if (is_jump(ins->op))
            next[n++] = s->labels[ins->arg];
        if (!ends_flow(ins->op))
            next[n++] = i + 1;
        while (n-- > 0) {
            if (next[n] >= s->n) {
                *error = "the code ends without RETURN_VALUE";
            } else if (depths[next[n]] < 0) {
                depths[next[n]] = after;
                todo[ntodo++] = next[n];
            } else if (depths[next[n]] != after) {
                *line = s->items[next[n]].pos.lineno;
                *error = "two paths reach this instruction with different stack depths";
            }
        }
    }
    free(todo);
    return !*error;
}

/* Whether every jump goes the way its instruction can: JUMP_BACKWARD back,
   all others forward. The compiler writes no other jump; the assembler's
   input might. */
static bool jumps_fit(const InstrSeq *s, const char **error, int *line)
{
    for (int i = 0; i < s->n; i++) {
        const Instr *ins = &s->items[i];
        if (is_jump(ins->op) && (s->labels[ins->arg] <= i) != (ins->op == JUMP_BACKWARD)) {
            *line = ins->pos.lineno;
            *error = ins->op == JUMP_BACKWARD ? "this jump can only go back"
                                              : "this jump can only go forward";
            return false;
        }
    }
    return true;
}

/* How many units an argument needs: one, and one EXTENDED_ARG for each
   further byte. */
static int units_for(unsigned arg)
{
    return 1 + (arg > 0xff) + (arg > 0xffff) + (arg > 0xffffff);
}

/* A jump's distance, counted from the instruction after it. */
static int distance(const InstrSeq *s, const int *offsets, int i)
{
    int from = offsets[i + 1], to = offsets[s->labels[s->items[i].arg]];
    return to >= from ? to - from : from - to;
}

/* The offset of every instruction, and of the end. A jump's size depends
   on its distance, and the distance on the sizes in between: start from one
   unit for every jump, and lay the code out again until no jump has to
   grow. Sizes only grow, so this ends. */
static void find_offsets(const InstrSeq *s, int *offsets)
{
    int *sizes = zeroed(s->n, sizeof *sizes);
    for (int i = 0; i < s->n; i++)
        sizes[i] = is_jump(s->items[i].op) ? 1 : units_for((unsigned)s->items[i].arg);
    for (bool grew = true; grew;) {
        grew = false;
        for (int i = 0; i < s->n; i++)
            offsets[i + 1] = offsets[i] + sizes[i];
        for (int i = 0; i < s->n; i++) {
            int size = is_jump(s->items[i].op) ? units_for((unsigned)distance(s, offsets, i)) : 0;
            if (size > sizes[i]) {
                sizes[i] = size;
                grew = true;
            }
        }
    }
    free(sizes);
}

bool assemble(Code *c, InstrSeq *in, const char **error, int *line)
{
    InstrSeq s = { 0 };
    lower(in, &s);
    int *depths = zeroed(s.n, sizeof *depths), *offsets = zeroed(s.n + 1, sizeof *offsets);
    bool ok = s.n > 0;
    if (!ok) {
        *line = 1;
        *error = "the code ends without RETURN_VALUE";
    }
    ok = ok && jumps_fit(&s, error, line) && stack_depths(&s, depths, &c->stacksize, error, line);
    if (ok) {
        find_offsets(&s, offsets);
        c->nunits = offsets[s.n];
        c->units = zeroed(c->nunits, sizeof *c->units);
        c->positions = zeroed(c->nunits, sizeof *c->positions);
        c->depths = zeroed(c->nunits, sizeof *c->depths);
        for (int i = 0; i < s.n; i++) {
            const Instr *ins = &s.items[i];
            unsigned arg = (unsigned)(is_jump(ins->op) ? distance(&s, offsets, i) : ins->arg);
            for (int u = offsets[i]; u < offsets[i + 1]; u++) {
                int below = offsets[i + 1] - 1 - u;     /* bytes after this one */
                c->units[u] = (CodeUnit){ below ? EXTENDED_ARG : (uint8_t)ins->op,
                                          (uint8_t)(arg >> (8 * below)) };
                c->positions[u] = ins->pos;
                c->depths[u] = depths[i];
            }
        }
    }
    free(depths);
    free(offsets);
    seq_free(&s);
    return ok;
}

/* ----------------------------------------------------------------- listing */

int code_decode(const Code *c, int i, int *op, int *arg)
{
    *arg = 0;
    do {
        *op = c->units[i].op;
        *arg = *arg << 8 | c->units[i].arg;
        i++;
    } while (*op == EXTENDED_ARG);
    return i;
}

static int jump_target(int op, int arg, int next)
{
    return op == JUMP_BACKWARD ? next - arg : next + arg;
}

static const char *name_of(const Code *c, int i, char **text)
{
    int64_t len;
    *text = i < c->nnames ? str_as_utf8(c->names[i], &len, false) : NULL;
    return *text ? *text : "?";
}

/* i is the index of the instruction after this one. */
void code_describe_arg(const Code *c, int i, int op, int arg, char *buf, size_t size)
{
    char *text = NULL;
    buf[0] = '\0';
    switch (opcode_arg(op)) {
    case ARG_CONST:
        text = arg < c->nconsts ? object_repr_alloc(c->consts[arg]) : NULL;
        snprintf(buf, size, "%s", text ? text : "?");
        break;
    case ARG_NAME:
        if (op == LOAD_ATTR)
            snprintf(buf, size, "%s%s", name_of(c, arg >> 1, &text),
                     arg & ATTR_METHOD ? " + NULL|self" : "");
        else
            snprintf(buf, size, "%s", name_of(c, op == IMPORT_NAME ? arg >> 2 : arg, &text));
        break;
    case ARG_BINARY_OP: snprintf(buf, size, "%s", binary_op_symbol(arg)); break;
    case ARG_COMPARE_OP: snprintf(buf, size, "%s", compare_symbol(arg)); break;
    case ARG_JUMP: snprintf(buf, size, "to %d", 2 * jump_target(op, arg, i)); break;
    default: break;
    }
    free(text);
}

/* One line for each instruction: its source line where that changes, its
   offset in bytes, the stack's depth before it, its name and argument. */
void code_dis(FILE *out, const Code *c)
{
    int line = -1;
    fprintf(out, "line  byte  depth  instruction\n");
    for (int i = 0, op, arg; i < c->nunits;) {
        int at = i;
        char text[80], depth[12] = "-";
        i = code_decode(c, i, &op, &arg);
        code_describe_arg(c, i, op, arg, text, sizeof text);
        if (c->depths[at] >= 0)
            snprintf(depth, sizeof depth, "%d", c->depths[at]);
        if (c->positions[at].lineno != line)
            fprintf(out, "%4d", line = c->positions[at].lineno);
        else
            fprintf(out, "    ");
        fprintf(out, "  %4d  %5s  ", 2 * at, depth);
        if (opcode_arg(op) == ARG_NONE)
            fprintf(out, "%s\n", opcode_name(op));
        else if (text[0])
            fprintf(out, "%-18s %3d (%s)\n", opcode_name(op), arg, text);
        else
            fprintf(out, "%-18s %3d\n", opcode_name(op), arg);
    }
    fprintf(out, "%d bytes, %d constant%s, %d name%s, stack size %d\n", 2 * c->nunits,
            c->nconsts, c->nconsts == 1 ? "" : "s", c->nnames, c->nnames == 1 ? "" : "s",
            c->stacksize);
}

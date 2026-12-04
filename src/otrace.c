/* --trace-ops: see otrace.h. This file only draws: binary_op() calls it
 * through op_hook and the evaluator through its own hook, which this file
 * uses only to know the line.
 */
#include <inttypes.h>
#include <string.h>

#include "otrace.h"
#include "trace.h"

static OTrace *tracing;         /* op_hook has no context argument */

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

/* The types drawn, each above its number table. */
static const struct { TypeObject *t; const char *id, *table; } types[] = {
    { &NoneType_Type, "t-NoneType", "none_as_number" },
    { &Bool_Type, "t-bool", "bool_as_number" },
    { &Int_Type, "t-int", "int_as_number" },
};
#define NTYPES (int)(sizeof types / sizeof types[0])

#define S(name) { NB_SLOT(name), #name }
static const struct { size_t offset; const char *name; } slots[] = {
    S(nb_add), S(nb_subtract), S(nb_multiply), S(nb_remainder), S(nb_power),
    S(nb_negative), S(nb_positive), S(nb_bool), S(nb_invert), S(nb_lshift),
    S(nb_rshift), S(nb_and), S(nb_xor), S(nb_or), S(nb_floor_divide), S(nb_true_divide),
};
#define NSLOTS (int)(sizeof slots / sizeof slots[0])

static void (*slot_fn(const TypeObject *t, size_t offset))(void)
{
    if (!t->as_number)
        return NULL;
    return *(void (*const *)(void))((const char *)t->as_number + offset);
}

static const char *slot_name(size_t offset)
{
    for (int i = 0; i < NSLOTS; i++)
        if (slots[i].offset == offset)
            return slots[i].name;
    return "?";
}

static const char *fn_name(void (*fn)(void))
{
    const char *n = fn ? slot_function_name(fn) : "NULL";
    return n ? n : "?";
}

static const char *type_id(const TypeObject *t)
{
    for (int i = 0; i < NTYPES; i++)
        if (types[i].t == t)
            return types[i].id;
    return NULL;
}

/* What a frame marks. */
typedef struct {
    bool v, w;                  /* the operands */
    const TypeObject *type;     /* a type whose as_number is being read */
    size_t slot;                /* ... and the slot read in its table */
    bool called;                /* the slot's function was just called */
    bool result;                /* draw the result */
} Marks;

static void field(FILE *out, bool first, const char *text, const char *to, const char *c)
{
    fputs(first ? "{\"t\": " : ", {\"t\": ", out);
    json_cstr(out, text);
    if (to) {
        fputs(", \"to\": ", out);
        json_cstr(out, to);
    }
    if (c) {
        fputs(", \"c\": ", out);
        json_cstr(out, c);
    }
    fputs("}", out);
}

static void operand(OTrace *tr, bool first, const char *id, const char *role, Object *o, bool on)
{
    FILE *out = tr->out;
    char title[80], value[40];
    object_repr(o, value, sizeof value);
    snprintf(title, sizeof title, "%s: %s", role, value);
    fprintf(out, "%s{\"id\": \"%s\", \"title\": ", first ? "" : ", ", id);
    json_cstr(out, title);
    fputs(on ? ", \"c\": \"on\"" : "", out);
    fputs(", \"fields\": [", out);
    const char *t = type_id(o->type);
    char buf[60];
    snprintf(buf, sizeof buf, "type %s", t ? "" : o->type->name);
    field(out, true, t ? "type" : buf, t, NULL);
    fputs("]}", out);
}

static void frame(OTrace *tr, const char *caption, Marks m)
{
    FILE *out = tr->out;
    char buf[120];
    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, caption);

    fputs(",\n \"rows\": [{\"label\": \"operands\", \"items\": [", out);
    if (tr->v) {
        operand(tr, true, "v", "v", tr->v, m.v);
        operand(tr, false, "w", "w", tr->w, m.w);
        if (m.result && tr->result)
            operand(tr, false, "r", "result", tr->result, true);
    }

    fputs("]},\n   {\"label\": \"type objects\", \"items\": [", out);
    for (int i = 0; i < NTYPES; i++) {
        const TypeObject *t = types[i].t;
        bool on = m.type == t;
        fprintf(out, "%s{\"id\": \"%s\", \"title\": ", i ? ",\n     " : "", types[i].id);
        json_cstr(out, t->name);
        fputs(on ? ", \"c\": \"on\"" : "", out);
        fputs(", \"fields\": [", out);
        snprintf(buf, sizeof buf, "base %s", t->base_type ? "" : "NULL");
        field(out, true, t->base_type ? "base" : buf, t->base_type ? type_id(t->base_type) : NULL,
              NULL);
        field(out, false, "as_number", types[i].table, on ? "on" : NULL);
        snprintf(buf, sizeof buf, "richcompare %s",
                 fn_name((void (*)(void))t->richcompare));
        field(out, false, buf, NULL, NULL);
        fputs("]}", out);
    }

    fputs("]},\n   {\"label\": \"number tables\", \"items\": [", out);
    for (int i = 0; i < NTYPES; i++) {
        const TypeObject *t = types[i].t;
        fprintf(out, "%s{\"id\": \"%s\", \"title\": ", i ? ",\n     " : "", types[i].table);
        json_cstr(out, types[i].table);
        fputs(m.type == t ? ", \"c\": \"on\"" : "", out);
        fputs(", \"fields\": [", out);
        for (int k = 0; k < NSLOTS; k++) {
            void (*fn)(void) = slot_fn(t, slots[k].offset);
            bool inherited = fn && t->base_type && fn == slot_fn(t->base_type, slots[k].offset);
            snprintf(buf, sizeof buf, "%s %s%s", slots[k].name, fn_name(fn),
                     inherited ? " (int's)" : "");
            bool on = m.type == t && m.slot == slots[k].offset;
            field(out, k == 0, buf, NULL, on ? (m.called ? "new" : "on") : NULL);
        }
        fputs("]}", out);
    }
    fputs("]}]}", out);
}

/* "Line 2, print(True + True): " */
static int line_prefix(OTrace *tr, char *buf, size_t size)
{
    if (!tr->stmt)
        return snprintf(buf, size, "%s", "");
    int line = tr->stmt->pos.lineno;
    const char *s = tr->src;
    for (int i = 1; i < line && *s; s++)
        if (*s == '\n')
            i++;
    while (*s == ' ')
        s++;
    const char *e = strchr(s, '\n');
    int len = (int)((e ? e : s + strlen(s)) - s);
    return snprintf(buf, size, "Line %d, %.*s: ", line, len, s);
}

static void on_op(const OpStep *s)
{
    OTrace *tr = tracing;
    char text[400], v[40], w[40], r[40];
    int n = line_prefix(tr, text, sizeof text);
    char *t = text + n;
    size_t room = sizeof text - (size_t)n;
    object_repr(s->v, v, sizeof v);
    object_repr(s->w, w, sizeof w);
    const char *slot = slot_name(s->slot);
    Marks m = { 0 };
    switch (s->kind) {
    case OP_START:
        tr->ops++;
        tr->v = s->v;
        tr->w = s->w;
        tr->result = NULL;
        tr->op_name = s->op_name;
        tr->caller = s->inplace ? "inplace_op" : "binary_op";
        snprintf(t, room, "the evaluator calls %s() with v = %s, w = %s and the "
                 "offset of %s, the slot for %s.", tr->caller, v, w, slot, s->op_name);
        m.v = m.w = true;
        break;
    case OP_SLOT_V:
        if (s->fn)
            snprintf(t, room, "binary_op1() reads %s in the number table of v's type, %s: "
                     "%s.", slot, s->type->name, fn_name((void (*)(void))s->fn));
        else
            snprintf(t, room, "binary_op1() reads %s in the number table of v's type, %s: "
                     "NULL. %s has no %s of its own.", slot, s->type->name, s->type->name,
                     tr->op_name);
        m.v = true;
        m.type = s->type;
        m.slot = s->slot;
        break;
    case OP_SLOT_W:
        if (s->type == s->v->type)
            snprintf(t, room, "w has the same type, so there is no second function to try.");
        else if (!s->fn && slot_fn(s->type, s->slot) &&
                 slot_fn(s->type, s->slot) == slot_fn(s->v->type, s->slot))
            snprintf(t, room, "w's type, %s, has the same function in %s, %s: it is tried "
                     "once, not twice.", s->type->name, slot,
                     fn_name(slot_fn(s->type, s->slot)));
        else if (!s->fn)
            snprintf(t, room, "w's type, %s, has NULL in %s: nothing to try there either.",
                     s->type->name, slot);
        else if (!slot_fn(s->v->type, s->slot))
            snprintf(t, room, "w's type, %s, has %s in %s, which is tried next, since "
                     "v's has none.", s->type->name, fn_name((void (*)(void))s->fn), slot);
        else
            snprintf(t, room, "w's type, %s, has %s in %s, which will be tried if v's "
                     "declines.", s->type->name, fn_name((void (*)(void))s->fn), slot);
        m.w = true;
        if (s->type != s->v->type) {
            m.type = s->type;
            m.slot = s->slot;
        }
        break;
    case OP_CALLED:
        tr->result = s->result;
        if (!s->result) {
            snprintf(t, room, "%s(%s, %s) fails.", fn_name((void (*)(void))s->fn), v, w);
        } else {
            object_repr(s->result, r, sizeof r);
            if (s->result == NotImplemented)
                snprintf(t, room, "%s(%s, %s) returns NotImplemented: it works only on "
                         "ints, so it declines.", fn_name((void (*)(void))s->fn), v, w);
            else
                snprintf(t, room, "%s(%s, %s) returns %s, and %s() returns it.",
                         fn_name((void (*)(void))s->fn), v, w, r, tr->caller);
        }
        m.type = s->type;
        m.slot = s->slot;
        m.called = true;
        m.result = true;
        break;
    case OP_SEQUENCE:
        snprintf(t, room, "no number slot took the operands, so %s() calls the sequence "
                 "slot %s of %s, %s, and returns what it returns.", tr->caller, s->seq_slot,
                 s->type->name, fn_name(s->seq_fn));
        m.v = m.w = true;
        break;
    case OP_TYPE_ERROR:
        tr->result = NULL;
        snprintf(t, room, "no type's function took the operands, so %s() raises "
                 "TypeError: unsupported operand type(s) for %s: '%s' and '%s'.",
                 tr->caller, s->op_name, s->v->type->name, s->w->type->name);
        m.v = m.w = true;
        break;
    }
    frame(tr, text, m);
}

void otrace_begin(OTrace *tr, FILE *out, const char *src)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    tracing = tr;
    op_hook = on_op;
    fputs("{\"frames\": [\n", out);
    frame(tr, "Before the program runs, type_ready() has filled the empty slots of bool's "
          "number table from its base, int: bool sets only nb_and, nb_xor and nb_or itself. "
          "NoneType has no base, so its table has only the nb_bool it sets.", (Marks){ 0 });
}

void otrace_eval_step(void *ctx, const Eval *ev, const EStep *s)
{
    OTrace *tr = ctx;
    (void)ev;
    if (s->kind == ESTEP_CALL && s->stmt)
        tr->stmt = s->stmt;
}

void otrace_end(OTrace *tr, const Eval *ev)
{
    char text[200];
    tr->stmt = NULL;
    tr->v = NULL;
    snprintf(text, sizeof text, "%s after %d binary operation%s.",
             ev->error ? "The program stopped with an error" : "The program has ended",
             tr->ops, tr->ops == 1 ? "" : "s");
    frame(tr, text, (Marks){ 0 });
    fputs("\n]}\n", tr->out);
    op_hook = NULL;
    tracing = NULL;
}

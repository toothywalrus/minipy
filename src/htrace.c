/* --trace-heap: see htrace.h. Like the other traces, this file only draws:
 * the evaluator and the objects call it through hooks and do not know what
 * is drawn.
 */
#include <inttypes.h>
#include <string.h>

#include "htrace.h"
#include "trace.h"

static HTrace *tracing;         /* object_hook has no context argument */

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

/* The static objects, in the order they are drawn: the ones a value can
   be, then the types, each under the objects that point at it. */
static struct { Object *o; const char *id, *title; } statics[] = {
    { &None_Object, "None", "None" },
    { (Object *)&True_Object, "True", "True" },
    { (Object *)&False_Object, "False", "False" },
    { &NoneType_Type.base, "t-NoneType", "NoneType" },
    { &Bool_Type.base, "t-bool", "bool" },
    { &Int_Type.base, "t-int", "int" },
    { &Type_Type.base, "t-type", "type" },
};
#define NSTATICS (int)(sizeof statics / sizeof statics[0])
#define NVALUES 3               /* statics[0..2] are values, the rest types */

static HObj *find(HTrace *tr, const Object *o)
{
    for (int i = 0; i < tr->nobjs; i++)
        if (tr->objs[i].o == o && !tr->objs[i].freed)
            return &tr->objs[i];
    return NULL;
}

static void on_object(Object *o, bool made)
{
    HTrace *tr = tracing;
    if (made) {
        tr->made++;
        if (tr->nobjs < HTRACE_OBJS) {
            HObj *h = &tr->objs[tr->nobjs++];
            const char *dealloc = slot_function_name((void (*)(void))o->type->dealloc);
            *h = (HObj){ .o = o, .id = tr->made, .tname = o->type->name,
                         .dealloc = dealloc ? dealloc : "its dealloc function", .shown = -1 };
            object_repr(o, h->value, sizeof h->value);
        }
        return;
    }
    HObj *h = find(tr, o);
    if (h)
        h->freed = true;        /* drawn once more, as freed */
}

/* An immortal object the program came to that is not one of the statics
   above: a small int, or an interned str made immortal, which a name's
   str is. From then on it is drawn with the statics, by its repr. */
static void note_shared(HTrace *tr, const Object *o)
{
    if (!o || !is_immortal(o))
        return;
    for (int i = 0; i < NSTATICS; i++)
        if (statics[i].o == o)
            return;
    for (int i = 0; i < tr->nshared; i++)
        if (tr->shared[i] == o)
            return;
    if (tr->nshared < HTRACE_SHARED)
        tr->shared[tr->nshared++] = o;
}

/* The id and title an object is drawn with; false if it is not drawn.
   Once an object is freed, malloc() may hand its address to a new one
   before the next frame, so freed says which of the two is meant. */
static bool name_of(HTrace *tr, const Object *o, bool freed, char *id, char *title, size_t size)
{
    for (int i = 0; i < NSTATICS; i++)
        if (statics[i].o == o) {
            snprintf(id, size, "%s", statics[i].id);
            snprintf(title, size, "%s", statics[i].title);
            return true;
        }
    for (int i = 0; i < tr->nshared; i++)
        if (tr->shared[i] == o) {
            snprintf(id, size, "s%d", i + 1);
            object_repr((Object *)o, title, size);
            return true;
        }
    for (int i = 0; i < tr->nobjs; i++)
        if (tr->objs[i].o == o && tr->objs[i].freed == freed) {
            snprintf(id, size, "h%d", tr->objs[i].id);
            snprintf(title, size, "%s #%d", tr->objs[i].tname, tr->objs[i].id);
            return true;
        }
    return false;
}

static const char *title_of(HTrace *tr, const Object *o, bool freed)
{
    static char id[40], title[40];
    if (name_of(tr, o, freed, id, title, sizeof title) ||
        name_of(tr, o, !freed, id, title, sizeof title))
        return title;
    return "an object not drawn";
}

/* The dealloc function of a drawn object's type, for the captions. */
static const char *dealloc_of(HTrace *tr, const Object *o)
{
    for (int i = 0; i < tr->nobjs; i++)
        if (tr->objs[i].o == o)
            return tr->objs[i].dealloc;
    return "its dealloc function";
}

/* An object a step released: freed by now, or still alive. */
static bool was_freed(HTrace *tr, const Object *o)
{
    for (int i = 0; i < tr->nobjs; i++)
        if (tr->objs[i].o == o && tr->objs[i].freed)
            return true;
    return false;
}

/* After "Its count reaches 0, and ... frees it": the objects that freeing
   it freed in turn, as their last references were given back. */
static void freed_in_turn(HTrace *tr, const Object *o, char *buf, size_t size)
{
    size_t n = 0;
    int k = 0, total = 0;
    for (int i = 0; i < tr->nobjs; i++)
        total += tr->objs[i].freed && tr->objs[i].o != o;
    for (int i = tr->nobjs; i-- > 0 && n < size;) {     /* the newest first */
        const HObj *h = &tr->objs[i];
        if (!h->freed || h->o == o)
            continue;
        k++;
        n += (size_t)snprintf(buf + n, size - n, "%s%s #%d",
                              k == 1 ? " Freeing it gives back its references, and "
                              : k == total ? " and " : ", ", h->tname, h->id);
    }
    if (k && n < size)
        snprintf(buf + n, size - n, " %s freed in turn.", k == 1 ? "is" : "are");
}

void htrace_begin(HTrace *tr, FILE *out, const char *src)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    for (int i = 0; i < NSTATICS; i++)
        tr->static_shown[i] = statics[i].o->refcnt;
    tracing = tr;
    object_hook = on_object;
    fputs("{\"frames\": [\n", out);
}

/* ------------------------------------------------------------- frames */

static void field(FILE *out, bool first, const char *text, const char *to, bool changed)
{
    fputs(first ? "{\"t\": " : ", {\"t\": ", out);
    json_cstr(out, text);
    if (to) {
        fputs(", \"to\": ", out);
        json_cstr(out, to);
    }
    fputs(changed ? ", \"c\": \"new\"}" : "}", out);
}

/* One object: header fields, then what its type adds. h is NULL for a
   static object. A freed object is drawn from what h kept. */
static void object_item(HTrace *tr, const Object *o, const HObj *h, int64_t shown,
                        const Object *on)
{
    FILE *out = tr->out;
    char id[40], title[40], buf[80];
    bool freed = h && h->freed, fresh = h && h->shown < 0;
    int64_t refcnt = freed ? 0 : o->refcnt;
    if (h) {
        snprintf(id, sizeof id, "h%d", h->id);
        snprintf(title, sizeof title, "%s #%d", h->tname, h->id);
    } else {
        name_of(tr, o, false, id, title, sizeof id);
    }
    fputs("{\"id\": ", out);
    json_cstr(out, id);
    fputs(", \"title\": ", out);
    json_cstr(out, freed ? strcat(title, ", freed") : title);
    fputs(freed ? ", \"c\": \"gone\"" : fresh ? ", \"c\": \"new\"" : o == on ? ", \"c\": \"on\"" : "", out);
    fputs(", \"fields\": [", out);
    snprintf(buf, sizeof buf, "refcnt %" PRId64, refcnt);
    field(out, true, buf, NULL, !fresh && refcnt != shown);
    if (!freed) {
        char tid[40], ttitle[40];
        if (name_of(tr, &o->type->base, false, tid, ttitle, sizeof tid))
            field(out, false, "type", tid, false);
        else {                  /* a type this figure does not draw */
            snprintf(buf, sizeof buf, "type %s", o->type->name);
            field(out, false, buf, NULL, false);
        }
    }
    if (h || o == True || o == False) {
        snprintf(buf, sizeof buf, "value %s", h ? h->value : o == True ? "1" : "0");
        field(out, false, buf, NULL, false);
    } else if (o->type != &Type_Type && o->type != &NoneType_Type) {
        char value[48];
        object_repr((Object *)o, value, sizeof value);
        snprintf(buf, sizeof buf, "value %s", value);
        field(out, false, buf, NULL, false);
    } else if (o->type == &Type_Type) {
        const TypeObject *t = (const TypeObject *)o;
        const char *d = slot_function_name((void (*)(void))t->dealloc);
        const char *r = slot_function_name((void (*)(void))t->repr);
        snprintf(buf, sizeof buf, "name \"%s\"", t->name);
        field(out, false, buf, NULL, false);
        snprintf(buf, sizeof buf, "dealloc %s", d ? d : "?");
        field(out, false, buf, NULL, false);
        snprintf(buf, sizeof buf, "repr %s", r ? r : "?");
        field(out, false, buf, NULL, false);
    }
    fputs("]}", out);
}

/* The counts that changed since the frame before, as a sentence. */
static void count_changes(HTrace *tr, char *buf, size_t size)
{
    size_t n = 0;
    int k = 0;
    buf[0] = '\0';
    for (int i = 0; i < NSTATICS + tr->nobjs && n < size; i++) {
        const char *title;
        int64_t was, now;
        if (i < NSTATICS) {
            title = statics[i].title;
            was = tr->static_shown[i];
            now = statics[i].o->refcnt;
        } else {
            HObj *h = &tr->objs[i - NSTATICS];
            if (h->shown < 0)
                continue;
            static char t[40];
            snprintf(t, sizeof t, "%s #%d", h->tname, h->id);
            title = t;
            was = h->shown;
            now = h->freed ? 0 : h->o->refcnt;
        }
        if (was == now)
            continue;
        n += (size_t)snprintf(buf + n, size - n, "%s%s %" PRId64 " → %" PRId64,
                              k++ ? ", " : " Counts: ", title, was, now);
    }
    if (k && n < size)
        snprintf(buf + n, size - n, ".");
}

static void frame(HTrace *tr, const Eval *ev, const char *text, const Object *on)
{
    FILE *out = tr->out;
    char caption[600], changes[300];
    count_changes(tr, changes, sizeof changes);
    snprintf(caption, sizeof caption, "%s%s", text, changes);
    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, caption);

    fputs(",\n \"rows\": [{\"label\": \"variables\", \"items\": [", out);
    bool first = true;
    int64_t pos = 0;
    const char *vname;
    Object *value;
    while (eval_next_var(ev, &pos, &vname, &value)) {
        char id[40], title[40];
        fprintf(out, "%s{\"id\": \"v-%s\", \"title\": ", first ? "" : ", ", vname);
        json_cstr(out, vname);
        if (name_of(tr, value, false, id, title, sizeof id)) {
            fputs(", \"to\": ", out);
            json_cstr(out, id);
        }
        bool changed = tr->changed && strcmp(tr->changed, vname) == 0;
        fputs(changed ? ", \"c\": \"new\"}" : "}", out);
        first = false;
    }

    fputs("]},\n   {\"label\": \"objects\", \"items\": [", out);
    for (int i = 0; i < NVALUES; i++) {
        fputs(i ? ",\n     " : "", out);
        object_item(tr, statics[i].o, NULL, tr->static_shown[i], on);
    }
    for (int i = 0; i < tr->nshared; i++) {
        fputs(",\n     ", out);
        object_item(tr, tr->shared[i], NULL, tr->shared[i]->refcnt, on);
    }
    for (int i = 0; i < tr->nobjs; i++) {
        HObj *h = &tr->objs[i];
        fputs(",\n     ", out);
        object_item(tr, h->o, h, h->shown, h->freed ? NULL : on);
    }

    fputs("]},\n   {\"label\": \"type objects\", \"items\": [", out);
    for (int i = NVALUES; i < NSTATICS; i++) {
        fputs(i > NVALUES ? ",\n     " : "", out);
        object_item(tr, statics[i].o, NULL, tr->static_shown[i], on);
    }
    fputs("]}]}", out);

    /* What this frame showed is what the next one compares with; the
       objects shown freed are not drawn again. */
    for (int i = 0; i < NSTATICS; i++)
        tr->static_shown[i] = statics[i].o->refcnt;
    int n = 0;
    for (int i = 0; i < tr->nobjs; i++) {
        if (tr->objs[i].freed)
            continue;
        tr->objs[i].shown = tr->objs[i].o->refcnt;
        tr->objs[n++] = tr->objs[i];
    }
    tr->nobjs = n;
    tr->changed = NULL;
}

/* "Line 2, b = a: " */
static int line_prefix(HTrace *tr, char *buf, size_t size)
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

void htrace_step(void *ctx, const Eval *ev, const EStep *s)
{
    HTrace *tr = ctx;
    char text[400];
    if (!tr->frames)
        frame(tr, ev, "Before the program runs, only the static objects exist. They are "
              "immortal: each count is 3 << 30, and incref() and decref() leave it there. "
              "Every object's header points at its type, and the types are objects too, whose "
              "type is type, itself included.", NULL);
    int n = line_prefix(tr, text, sizeof text);
    char *t = text + n;
    size_t room = sizeof text - (size_t)n;
    switch (s->kind) {
    case ESTEP_CALL:
        if (s->stmt)
            tr->stmt = s->stmt;
        return;
    case ESTEP_RETURN:
        /* An expression statement's value is not used: exec_stmt() gives
           it back. */
        if (s->stmt && s->stmt->kind == Expr_kind && !ev->error) {
            snprintf(t, room, "the value of the expression statement is not used, so "
                     "exec_stmt() gives its reference back.");
            frame(tr, ev, text, NULL);
        }
        return;
    case ESTEP_BRANCH:
    case ESTEP_PRINT:
        if (s->kind == ESTEP_PRINT)
            snprintf(tr->printed, sizeof tr->printed, "%s", s->text);
        return;                 /* drawn by the steps around them */
    case ESTEP_ERROR:
        snprintf(t, room, "the program stops: %s.", s->text);
        frame(tr, ev, text, NULL);
        return;
    case ESTEP_STORE:
        tr->changed = s->name;
        if (!s->value && !ev->ending) {
            n = snprintf(t, room, "delete_name() deletes %s from the dict of variables, which "
                         "gives back its reference to %s", s->name, title_of(tr, s->old, true));
            if (was_freed(tr, s->old)) {
                n += snprintf(t + n, room - (size_t)n, ". Its count reaches 0, and %s(), the "
                              "dealloc slot of its type, frees it.", dealloc_of(tr, s->old));
                freed_in_turn(tr, s->old, t + n, room - (size_t)n);
            } else {
                snprintf(t + n, room - (size_t)n, ".");
            }
            frame(tr, ev, text, NULL);
            return;
        }
        if (!s->value) {
            tr->stmt = NULL;
            n = snprintf(text, sizeof text, "The program is over, and eval_free() gives back "
                         "%s's reference to %s", s->name, title_of(tr, s->old, true));
            if (was_freed(tr, s->old)) {
                n += snprintf(text + n, sizeof text - (size_t)n, ". Its count reaches 0, and "
                              "%s(), the dealloc slot of its type, frees it.",
                              dealloc_of(tr, s->old));
                freed_in_turn(tr, s->old, text + n, sizeof text - (size_t)n);
            } else
                snprintf(text + n, sizeof text - (size_t)n, ".");
            frame(tr, ev, text, NULL);
            return;
        }
        n = snprintf(t, room, "store() binds %s to %s: the dict of variables keeps a reference "
                     "to it, and store() gives back the one it was handed.", s->name,
                     title_of(tr, s->value, false));
        if (s->old)
            n += snprintf(t + n, room - (size_t)n, " %s no longer refers to %s, so store() "
                          "gives back that reference.", s->name, title_of(tr, s->old, true));
        if (s->old && was_freed(tr, s->old)) {
            n += snprintf(t + n, room - (size_t)n, " Its count reaches 0, and %s(), the "
                          "dealloc slot of its type, frees it.", dealloc_of(tr, s->old));
            freed_in_turn(tr, s->old, t + n, room - (size_t)n);
        }
        frame(tr, ev, text, s->value);
        return;
    case ESTEP_VALUE:
        break;
    }
    const Expr *e = s->expr;
    note_shared(tr, s->value);
    const char *v = title_of(tr, s->value, false);
    const HObj *made = s->value ? find(tr, s->value) : NULL;
    bool interned = s->value && is_str(s->value) &&
                    ((const StrObject *)s->value)->interned != STR_NOT_INTERNED;
    switch (e->kind) {
    case Constant_kind:
        if (s->value && int_is_small(s->value))
            snprintf(t, room, "eval() returns the small int %s, made when minipy started: "
                     "immortal, so its count does not change.", v);
        else if (e->v.Constant.kind == CONST_INT)
            snprintf(t, room, "eval() makes a new int object, %s, for the constant %.*s and "
                     "returns the one reference to it.", v, e->v.Constant.len, e->v.Constant.s);
        else if (interned && made && made->shown < 0)
            snprintf(t, room, "eval() makes a new str object, %s, for the constant, interns "
                     "it, and returns the one reference to it; the table of interned strs "
                     "holds no reference.", v);
        else if (interned && is_immortal(s->value))
            snprintf(t, room, "eval() finds the constant in the table of interned strs: %s, "
                     "the str of a name, immortal.", v);
        else if (interned)
            snprintf(t, room, "eval() finds the constant in the table of interned strs, %s, "
                     "and returns a new reference to it.", v);
        else if (e->v.Constant.kind == CONST_FLOAT || e->v.Constant.kind == CONST_STR)
            snprintf(t, room, "eval() makes a new %s object, %s, for the constant and "
                     "returns the one reference to it.", s->value->type->name, v);
        else
            snprintf(t, room, "eval() returns a new reference to %s, a static object.", v);
        break;
    case Name_kind:
        snprintf(t, room, "eval() looks up %s and returns a new reference to %s.",
                 e->v.Name.id, v);
        break;
    case Call_kind: {
        /* print(...), type(x), len(x) and the like, or xs.append(v). */
        const Expr *f = e->v.Call.func;
        const char *name = f->kind == Name_kind ? f->v.Name.id : f->v.Attribute.attr;
        if (strcmp(name, "print") == 0)
            snprintf(t, room, "print() writes \"%s\", gives back its references to its "
                     "arguments, and returns a new reference to None.", tr->printed);
        else if (strcmp(name, "type") == 0)
            snprintf(t, room, "type() reads the type pointer in its argument's header, "
                     "returns a new reference to that type object, %s, and gives back its "
                     "reference to the argument.", v);
        else
            snprintf(t, room, "%s() returns a new reference to %s, and the call gives back "
                     "its references to the arguments.", name, v);
        break;
    }
    case BinOp_kind:
        snprintf(t, room, "binop() returns a new reference to the result, %s, and eval() "
                 "gives back its references to the operands.", v);
        break;
    case Compare_kind:
        snprintf(t, room, "the comparison is %s: eval() returns a new reference to it and "
                 "gives back its references to the operands.", v);
        break;
    case List_kind:
    case Tuple_kind:
    case Dict_kind: {
        /* The display's object takes over the references eval() returned
           for its items: list_from(), tuple_from(), dict_from(). */
        int64_t n = e->kind == List_kind ? e->v.List.elts.n
                  : e->kind == Tuple_kind ? e->v.Tuple.elts.n : 2 * e->v.Dict.keys.n;
        if (n)
            snprintf(t, room, "eval() makes %s, which takes over the %" PRId64 " reference%s "
                     "eval() returned for %s, and returns the one reference to it.", v, n,
                     n == 1 ? "" : "s", e->kind == Dict_kind ? "its keys and values"
                     : n == 1 ? "its item" : "its items");
        else
            snprintf(t, room, "eval() makes %s, empty, and returns the one reference to it.", v);
        break;
    }
    case Subscript_kind:
        snprintf(t, room, "object_getitem() returns a new reference to the item, %s, and "
                 "eval() gives back its references to the container and the index.", v);
        break;
    default:
        snprintf(t, room, "eval() returns a reference to %s.", v);
    }
    frame(tr, ev, text, s->value);
}

void htrace_end(HTrace *tr, const Eval *ev)
{
    char text[200];
    tr->stmt = NULL;
    snprintf(text, sizeof text, "%s%d heap objects were made and %" PRId64 " freed.",
             ev->error ? "Stopped with an error. " : "The program has ended: ", tr->made,
             objects_freed);
    frame(tr, ev, text, NULL);
    fputs("\n]}\n", tr->out);
    object_hook = NULL;
    tracing = NULL;
}

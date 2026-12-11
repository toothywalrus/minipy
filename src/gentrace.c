/* --trace-gens: see gentrace.h. Like the other traces, this file only
 * draws: the collector and the objects call it through hooks.
 */
#include <inttypes.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "gentrace.h"
#include "trace.h"

#define UNREACHABLE NUM_GENERATIONS     /* a row of its own, during a collection */

static NTrace *tracing;         /* the hooks have no context argument */
static int made;                /* objects made since ntrace_begin() */

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

static void add(char *buf, size_t size, const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;

static void add(char *buf, size_t size, const char *fmt, ...)
{
    size_t n = strlen(buf);
    if (n + 1 >= size)
        return;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf + n, size - n, fmt, ap);
    va_end(ap);
}

static NObj *add_obj(NTrace *tr, const Object *o, int id)
{
    if (tr->nobjs == tr->cap) {
        tr->cap = tr->cap ? 2 * tr->cap : 64;
        tr->objs = realloc(tr->objs, sizeof *tr->objs * (size_t)tr->cap);
        if (!tr->objs) {
            perror("minipy");
            exit(2);
        }
    }
    NObj *c = &tr->objs[tr->nobjs++];
    *c = (NObj){ .o = o, .id = id, .tname = o->type->name, .gen = -1 };
    return c;
}

static void on_object(Object *o, bool is_new)
{
    NTrace *tr = tracing;
    if (is_new) {
        made++;
        if (o->type->traverse)
            add_obj(tr, o, made);
        return;
    }
    if (!o->type->traverse)
        return;
    for (int i = tr->nobjs; i-- > 0;)
        if (tr->objs[i].o == o && !tr->objs[i].freed) {
            tr->objs[i].freed = true;
            return;
        }
}

/* The live entry for o; one is made for a container from before the trace
   began, the variables' dict (id 0). */
static NObj *find(NTrace *tr, const Object *o)
{
    for (int i = tr->nobjs; i-- > 0;)
        if (tr->objs[i].o == o && !tr->objs[i].freed)
            return &tr->objs[i];
    return add_obj(tr, o, 0);
}

static void name_of(const NObj *c, char *buf, size_t size)
{
    if (c->id)
        snprintf(buf, size, "%s #%d", c->tname, c->id);
    else
        snprintf(buf, size, "the variables' dict");
}

static void cell(FILE *out, bool *first, const char *text, const char *c)
{
    fputs(*first ? "{\"t\": " : ", {\"t\": ", out);
    *first = false;
    json_cstr(out, text);
    if (c)
        fprintf(out, ", \"c\": \"%s\"", c);
    fputs("}", out);
}

/* One row: the containers of list, in its order, and those freed since
   the last frame that were drawn in this row then. */
static void row(NTrace *tr, int r, const GCHead *list, const char *label)
{
    FILE *out = tr->out;
    fputs(",\n  {\"label\": ", out);
    json_cstr(out, label);
    fputs(", \"row\": [", out);
    bool first = true;
    char nm[60];
    if (list)
        for (const GCHead *g = list->next; g != list; g = g->next) {
            NObj *c = find(tr, FROM_GC(g));
            name_of(c, nm, sizeof nm);
            cell(out, &first, nm, c->gen == -1 ? "new" : c->gen != r ? "on" : NULL);
        }
    for (int i = 0; i < tr->nobjs; i++) {
        NObj *c = &tr->objs[i];
        if (c->freed && !c->drawn_freed && c->gen == r) {
            name_of(c, nm, sizeof nm);
            cell(out, &first, nm, "gone");
        }
    }
    fputs("]", out);
    if (first)
        fputs(", \"text\": \"(empty)\"", out);
    fputs("}", out);
}

static void frame(NTrace *tr, const char *caption, const GCHead *unreachable)
{
    FILE *out = tr->out;
    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, caption);
    fputs(",\n \"blocks\": [{\"label\": \"variables\", \"row\": [", out);
    bool first = true;
    int64_t pos = 0;
    const char *name;
    Object *value;
    while (!tr->ending && eval_next_var(tr->ev, &pos, &name, &value)) {
        if (!value->type->traverse)
            continue;
        char text[100], nm[60];
        name_of(find(tr, value), nm, sizeof nm);
        snprintf(text, sizeof text, "%s → %s", name, nm);
        cell(out, &first, text, NULL);
    }
    fputs("]", out);
    if (first)
        fputs(", \"text\": \"(none that refer to a container)\"", out);
    fputs("}", out);
    for (int i = 0; i < NUM_GENERATIONS; i++) {
        char label[120];
        GCGeneration *g = &gc_generations[i];
        snprintf(label, sizeof label, "generation %d: count %" PRId64 ", threshold %" PRId64,
                 i, g->count, g->threshold);
        row(tr, i, &g->head, label);
    }
    bool gone_unreachable = false;
    for (int i = 0; i < tr->nobjs; i++)
        if (tr->objs[i].freed && !tr->objs[i].drawn_freed && tr->objs[i].gen == UNREACHABLE)
            gone_unreachable = true;
    if (unreachable || gone_unreachable)
        row(tr, UNREACHABLE, unreachable, "unreachable");
    fputs("]}", out);

    /* what this frame showed, for the next one to compare with */
    for (int i = 0; i < tr->nobjs; i++)
        if (tr->objs[i].freed)
            tr->objs[i].drawn_freed = true;
    for (int i = 0; i < NUM_GENERATIONS; i++) {
        const GCHead *h = &gc_generations[i].head;
        for (const GCHead *g = h->next; g != h; g = g->next)
            find(tr, FROM_GC(g))->gen = i;
        tr->counts[i] = gc_generations[i].count;
    }
    if (unreachable)
        for (const GCHead *g = unreachable->next; g != unreachable; g = g->next)
            find(tr, FROM_GC(g))->gen = UNREACHABLE;
}

/* "list #2", "list #2 and list #3", "a, b and c": the containers, not yet
   drawn freed, for which pick says yes. Returns how many. */
static int names(NTrace *tr, char *buf, size_t size, bool (*pick)(const NObj *))
{
    int n = 0, total = 0;
    for (int i = 0; i < tr->nobjs; i++)
        total += pick(&tr->objs[i]);
    for (int i = 0; i < tr->nobjs; i++) {
        if (!pick(&tr->objs[i]))
            continue;
        char nm[60];
        name_of(&tr->objs[i], nm, sizeof nm);
        n++;
        add(buf, size, "%s%s", n == 1 ? "" : n == total ? " and " : ", ", nm);
    }
    return total;
}

static bool is_freed(const NObj *c) { return c->freed && !c->drawn_freed && c->gen >= 0; }
static bool is_new(const NObj *c) { return !c->freed && c->gen == -1 && c->id; }

static void made_and_freed(NTrace *tr, char *cap, size_t size)
{
    char list[600] = "";
    if (tr->frames == 0 && gc_is_tracked(tr->ev->globals))
        add(cap, size, "The variables' dict, which minipy made before the program started, "
            "is a container too, in generation 0. ");
    int n = names(tr, list, sizeof list, is_new);
    if (n)
        add(cap, size, "Made in generation 0: %s. ", list);
    list[0] = '\0';
    n = names(tr, list, sizeof list, is_freed);
    if (n)
        add(cap, size, "Freed by %s count%s: %s. ", n == 1 ? "its" : "their",
            n == 1 ? "" : "s", list);
}

static const char *const ordinal[] = { "0", "1", "2" };

static void on_gc(const GCStep *s)
{
    NTrace *tr = tracing;
    char cap[2000] = "";
    int g = s->generation;
    switch (s->kind) {
    case GC_BEGIN:
        made_and_freed(tr, cap, sizeof cap);
        if (tr->ending)
            add(cap, sizeof cap, "The program has ended and its variables are gone; minipy "
                "collects every generation once more. ");
        else if (s->automatic)
            add(cap, sizeof cap, "Before the next statement: generation %s's count, %" PRId64
                ", is above its threshold, %" PRId64 ", so generation %s is collected. ",
                ordinal[g], tr->counts[g], gc_generations[g].threshold, ordinal[g]);
        else
            add(cap, sizeof cap, "gc.collect(%s) collects generation %s. ",
                g == NUM_GENERATIONS - 1 ? "" : ordinal[g], ordinal[g]);
        if (g > 0)
            add(cap, sizeof cap, "The younger generation%s %s collected with it: %s "
                "list%s joined generation %s's. ", g > 1 ? "s" : "", g > 1 ? "are" : "is",
                g > 1 ? "their" : "its", g > 1 ? "s have" : " has", ordinal[g]);
        add(cap, sizeof cap, "The count%s of the generation%s collected go%s back to 0",
            g ? "s" : "", g ? "s" : "", g ? "" : "es");
        if (g + 1 < NUM_GENERATIONS)
            add(cap, sizeof cap, ", and generation %s's goes up by 1: one more collection "
                "of the generation below it. ", ordinal[g + 1]);
        else
            add(cap, sizeof cap, ". ");
        frame(tr, cap, NULL);
        return;
    case GC_FOUND: {
        int64_t n = 0;
        for (const GCHead *h = s->young->next; h != s->young; h = h->next)
            n++;
        if (n + s->n == 0)
            add(cap, sizeof cap, "No container is left to look at. ");
        else
            add(cap, sizeof cap, "update_refs(), subtract_refs() and move_unreachable() look "
                "at the %" PRId64 " container%s in generation %s and nothing else. ", n + s->n,
                n + s->n == 1 ? "" : "s", ordinal[g]);
        if (s->n) {
            char list[600] = "";
            for (const GCHead *h = s->unreachable->next; h != s->unreachable; h = h->next) {
                char nm[60];
                name_of(find(tr, FROM_GC(h)), nm, sizeof nm);
                add(list, sizeof list, "%s%s", list[0] ? ", " : "", nm);
            }
            add(cap, sizeof cap, "Unreachable: %s. ", list);
        } else {
            add(cap, sizeof cap, "Nothing is unreachable. ");
        }
        frame(tr, cap, s->unreachable);
        return;
    }
    case GC_END: {
        char list[600] = "";
        int n = names(tr, list, sizeof list, is_freed);
        if (n)
            add(cap, sizeof cap, "delete_garbage() has cleared them, and their counts freed "
                "%s. ", list);
        const GCHead *old = &gc_generations[g + 1 < NUM_GENERATIONS ? g + 1 : g].head;
        bool survivors = false;
        for (const GCHead *h = old->next; h != old; h = h->next)
            if (find(tr, FROM_GC(h))->gen != g + 1)
                survivors = true;
        if (!survivors)
            add(cap, sizeof cap, "Nothing is left to move up.");
        else if (g + 1 < NUM_GENERATIONS)
            add(cap, sizeof cap, "The containers that survived move up to generation %s. ",
                ordinal[g + 1]);
        else
            add(cap, sizeof cap, "The containers that survived stay in generation 2. ");
        frame(tr, cap, NULL);
        return;
    }
    default:
        return;
    }
}

void ntrace_begin(NTrace *tr, FILE *out, const char *src, const Eval *ev)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    tr->ev = ev;
    tracing = tr;
    made = 0;
    object_hook = on_object;
    gc_hook = on_gc;
    fputs("{\"frames\": [\n", out);
}

static void line_prefix(NTrace *tr, char *buf, size_t size)
{
    int line = tr->stmt->pos.lineno;
    const char *s = tr->src;
    for (int i = 1; i < line && *s; s++)
        if (*s == '\n')
            i++;
    while (*s == ' ')
        s++;
    const char *e = strchr(s, '\n');
    int len = (int)((e ? e : s + strlen(s)) - s);
    if (len > 0 && s[len - 1] == ':')
        len--;
    snprintf(buf, size, "Line %d, %.*s: ", line, len, s);
}

void ntrace_eval_step(void *ctx, const Eval *ev, const EStep *s)
{
    NTrace *tr = ctx;
    (void)ev;
    if (s->kind == ESTEP_CALL && s->stmt) {
        if (tr->depth++ == 0)
            tr->stmt = s->stmt;
    } else if (s->kind == ESTEP_RETURN && s->stmt) {
        if (--tr->depth == 0) {
            char cap[2000];
            line_prefix(tr, cap, sizeof cap);
            made_and_freed(tr, cap, sizeof cap);
            frame(tr, cap, NULL);
        }
    }
}

/* eval_free() has freed the variables' dict, quietly: the hooks do not
   see the interpreter's own objects go. */
void ntrace_ending(NTrace *tr)
{
    tr->ending = true;
    for (int i = 0; i < tr->nobjs; i++)
        if (tr->objs[i].id == 0 && !tr->objs[i].freed)
            tr->objs[i].freed = tr->objs[i].drawn_freed = true;
}

void ntrace_end(NTrace *tr)
{
    fputs("\n]}\n", tr->out);
    free(tr->objs);
    object_hook = NULL;
    gc_hook = NULL;
    tracing = NULL;
}

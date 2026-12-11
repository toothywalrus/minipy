/* --trace-collect: see ctrace.h. Like the other traces, this file only
 * draws: the collector and the objects call it through hooks.
 */
#include <inttypes.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "ctrace.h"
#include "trace.h"

static CTrace *tracing;         /* the hooks have no context argument */

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

static CObj *add_obj(CTrace *tr, const Object *o, int id)
{
    if (tr->nobjs == tr->cap) {
        tr->cap = tr->cap ? 2 * tr->cap : 64;
        tr->objs = realloc(tr->objs, sizeof *tr->objs * (size_t)tr->cap);
        if (!tr->objs) {
            perror("minipy");
            exit(2);
        }
    }
    CObj *c = &tr->objs[tr->nobjs++];
    *c = (CObj){ .o = o, .id = id, .tname = o->type->name, .gc_refs = -1 };
    return c;
}

static int made;                /* objects made since ctrace_begin() */

static void on_object(Object *o, bool is_new)
{
    CTrace *tr = tracing;
    if (is_new) {
        made++;
        if (o->type->traverse)
            add_obj(tr, o, made);
        return;
    }
    if (!o->type->traverse)
        return;                 /* only containers are drawn */
    for (int i = tr->nobjs; i-- > 0;)
        if (tr->objs[i].o == o && !tr->objs[i].freed) {
            tr->objs[i].freed = true;
            return;
        }
}

/* The live entry for o; one is made for a container from before the trace
   began, the variables' dict (id 0). */
static CObj *find(CTrace *tr, const Object *o)
{
    for (int i = tr->nobjs; i-- > 0;)
        if (tr->objs[i].o == o && !tr->objs[i].freed)
            return &tr->objs[i];
    return o->type->traverse && gc_is_tracked(o) ? add_obj(tr, o, 0) : NULL;
}

static void name_of(const CObj *c, char *buf, size_t size)
{
    if (c->id)
        snprintf(buf, size, "%s #%d", c->tname, c->id);
    else
        snprintf(buf, size, "the variables' dict");
}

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

/* A list of names: "list #2", "list #2 and list #3", "a, b and c". */
static void names(char *buf, size_t size, CObj **cs, int n)
{
    for (int i = 0; i < n; i++) {
        char nm[60];
        name_of(cs[i], nm, sizeof nm);
        add(buf, size, "%s%s", i == 0 ? "" : i == n - 1 ? " and " : ", ", nm);
    }
}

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

static void short_repr(const Object *o, char *buf, size_t size)
{
    char r[40];
    object_repr((Object *)o, r, sizeof r);
    if (strlen(r) > 14)
        strcpy(r + 11, "...");
    snprintf(buf, size, "%s", r);
}

typedef struct { const Object **items; int n, cap; } Refs;

static int collect_ref(Object *o, void *arg)
{
    Refs *r = arg;
    if (r->n == r->cap) {
        r->cap = r->cap ? 2 * r->cap : 16;
        r->items = realloc(r->items, sizeof *r->items * (size_t)r->cap);
        if (!r->items) {
            perror("minipy");
            exit(2);
        }
    }
    r->items[r->n++] = o;
    return 0;
}

static void box(CTrace *tr, CObj *c, const Object *on, bool first)
{
    FILE *out = tr->out;
    char id[16], title[60], text[100];
    snprintf(id, sizeof id, "h%d", c->id);
    name_of(c, title, sizeof title);
    fputs(first ? "\n  {\"id\": " : ",\n  {\"id\": ", out);
    json_cstr(out, id);
    fputs(", \"title\": ", out);
    json_cstr(out, c->id ? title : "variables (dict)");
    if (c->freed) {
        fputs(", \"c\": \"gone\", \"fields\": [", out);
        field(out, true, "freed", NULL, false);
        fputs("]}", out);
        return;
    }
    c->shown = true;
    fputs(c->o == on ? ", \"c\": \"on\"" : "", out);
    fputs(", \"fields\": [", out);
    snprintf(text, sizeof text, "refcnt %" PRId64, c->o->refcnt);
    field(out, true, text, NULL, false);
    if (tr->show_refs) {
        int64_t g = AS_GC(c->o)->gc_refs;
        snprintf(text, sizeof text, "gc_refs %" PRId64, g);
        field(out, false, text, NULL, c->gc_refs >= 0 && c->gc_refs != g);
    }
    Refs r = { 0 };
    c->o->type->traverse((Object *)c->o, collect_ref, &r);
    /* traverse visits a list's items last to first, a dict's in order,
       key then value: put them back in the list's order to draw. */
    bool dict = c->o->type == &Dict_Type;
    if (!dict)
        for (int i = 0, j = r.n - 1; i < j; i++, j--) {
            const Object *t = r.items[i];
            r.items[i] = r.items[j];
            r.items[j] = t;
        }
    for (int j = 0; j < r.n; j += dict ? 2 : 1) {
        const Object *it = r.items[dict ? j + 1 : j];
        char lead[60], rr[40], to[16];
        if (dict) {
            short_repr(r.items[j], rr, sizeof rr);
            snprintf(lead, sizeof lead, "%s:", rr);
        } else {
            snprintf(lead, sizeof lead, "[%d]", j);
        }
        CObj *t = it->type->traverse ? find(tr, it) : NULL;
        if (t && gc_is_tracked(it)) {
            snprintf(to, sizeof to, "h%d", t->id);
            field(out, false, lead, to, false);
        } else {
            short_repr(it, rr, sizeof rr);
            snprintf(text, sizeof text, "%s %s", lead, rr);
            field(out, false, text, NULL, false);
        }
    }
    free(r.items);
    fputs("]}", out);
}

static void frame(CTrace *tr, const GCStep *s, const char *caption)
{
    FILE *out = tr->out;
    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, caption);
    fprintf(out, ",\n \"rows\": [{\"label\": \"generation %d\", \"items\": [",
            tr->generation);
    bool first = true;
    for (GCHead *g = tr->young->next; g != tr->young; g = g->next) {
        box(tr, find(tr, FROM_GC(g)), s->op, first);
        first = false;
    }
    for (int i = 0; i < tr->nobjs; i++)     /* freed since the last frame */
        if (tr->objs[i].freed && tr->objs[i].shown && !tr->objs[i].drawn_freed &&
            !tr->objs[i].was_unreachable) {
            box(tr, &tr->objs[i], NULL, first);
            first = false;
        }
    fputs("]},\n {\"label\": \"unreachable\", \"items\": [", out);
    first = true;
    if (s->unreachable)
        for (GCHead *g = s->unreachable->next; g != s->unreachable; g = g->next) {
            box(tr, find(tr, FROM_GC(g)), s->op, first);
            first = false;
        }
    for (int i = 0; i < tr->nobjs; i++)
        if (tr->objs[i].freed && tr->objs[i].shown && !tr->objs[i].drawn_freed &&
            tr->objs[i].was_unreachable) {
            box(tr, &tr->objs[i], NULL, first);
            first = false;
        }
    fputs("]}]}", out);

    for (int i = 0; i < tr->nobjs; i++) {
        CObj *c = &tr->objs[i];
        if (c->freed) {
            c->drawn_freed = true;
            continue;
        }
        c->was_unreachable = gc_is_tracked(c->o) && AS_GC(c->o)->unreachable;
        c->gc_refs = tr->show_refs && gc_is_tracked(c->o) ? AS_GC(c->o)->gc_refs : -1;
    }
}

/* The containers whose gc_refs changed since the last frame, and those
   that moved from unreachable back to the tracked list. */
static void changes(CTrace *tr, char *cap, size_t size, bool moves)
{
    CObj *back[32];
    int nback = 0, k = 0;
    for (int i = 0; i < tr->nobjs; i++) {
        CObj *c = &tr->objs[i];
        if (c->freed || !gc_is_tracked(c->o))
            continue;
        GCHead *g = AS_GC(c->o);
        if (moves && c->was_unreachable && !g->unreachable) {
            if (nback < 32)
                back[nback++] = c;
            continue;
        }
        if (c->gc_refs >= 0 && c->gc_refs != g->gc_refs) {
            char nm[60];
            name_of(c, nm, sizeof nm);
            add(cap, size, "%s%s's gc_refs %" PRId64 " → %" PRId64, k++ ? ", " : "",
                nm, c->gc_refs, g->gc_refs);
        }
    }
    if (k)
        add(cap, size, ". ");
    if (nback) {
        names(cap, size, back, nback);
        add(cap, size, " %s back from unreachable to the end of the tracked list, with "
            "gc_refs 1: the scan will come to %s again. The tracked list is now: ",
            nback == 1 ? "goes" : "go", nback == 1 ? "it" : "them");
        int n = 0;
        for (GCHead *g = tr->young->next; g != tr->young; g = g->next) {
            char nm[60];
            name_of(find(tr, FROM_GC(g)), nm, sizeof nm);
            add(cap, size, "%s%s", n++ ? ", " : "", nm);
        }
        add(cap, size, ". ");
    }
}

static void freed_since(CTrace *tr, char *cap, size_t size)
{
    CObj *f[64];
    int n = 0;
    for (int i = 0; i < tr->nobjs; i++)
        if (tr->objs[i].freed && tr->objs[i].shown && !tr->objs[i].drawn_freed && n < 64)
            f[n++] = &tr->objs[i];
    if (n) {
        add(cap, size, "Freed by their counts: ");
        names(cap, size, f, n);
        add(cap, size, ". ");
    }
}

static void on_gc(const GCStep *s)
{
    CTrace *tr = tracing;
    char cap[2000] = "", nm[60] = "";
    tr->young = s->young;
    for (int i = 0; i < NUM_GENERATIONS; i++)
        if (s->young == &gc_generations[i].head)
            tr->generation = i;
    CObj *c = s->op && (s->kind != GC_CLEARED) ? find(tr, s->op) : NULL;
    if (s->op && s->kind == GC_CLEARED) {
        for (int i = tr->nobjs; i-- > 0;)
            if (tr->objs[i].o == s->op && !tr->objs[i].drawn_freed) {
                c = &tr->objs[i];
                break;
            }
    }
    if (c)
        name_of(c, nm, sizeof nm);
    int n = 0;
    for (GCHead *g = tr->young->next; g != tr->young; g = g->next)
        n++;
    if (tr->empty && s->kind != GC_BEGIN)
        return;
    switch (s->kind) {
    case GC_BEGIN:
        tr->show_refs = false;
        tr->empty = n == 0;
        if (tr->ending)
            add(cap, sizeof cap, "The program has ended and its variables are gone; minipy "
                "collects once more. ");
        else if (s->automatic)
            add(cap, sizeof cap, "An automatic collection of generation %d starts. ",
                s->generation);
        else
            add(cap, sizeof cap, "gc.collect() starts. ");
        freed_since(tr, cap, sizeof cap);
        if (n && s->generation == NUM_GENERATIONS - 1)
            add(cap, sizeof cap, "%d container%s %s tracked.", n, n == 1 ? "" : "s",
                n == 1 ? "is" : "are");
        else if (n)
            add(cap, sizeof cap, "%d container%s %s in generation%s.", n, n == 1 ? "" : "s",
                n == 1 ? "is" : "are", s->generation ? "s 0 and 1, merged" : " 0");
        else
            add(cap, sizeof cap, "No container is tracked, so there is nothing to do.");
        break;
    case GC_UPDATED:
        tr->show_refs = true;
        add(cap, sizeof cap, "update_refs(): each container's gc_refs starts as its refcnt.");
        break;
    case GC_SUBTRACTED:
        add(cap, sizeof cap, "subtract_refs() traverses %s: for each reference it holds to a tracked "
            "container, 1 comes off that container's gc_refs. ", nm);
        changes(tr, cap, sizeof cap, false);
        for (GCHead *g = tr->young->next; g != tr->young; g = g->next)
            find(tr, FROM_GC(g))->outside = g->gc_refs;
        break;
    case GC_REACHABLE:
        if (c->outside > 0)
            add(cap, sizeof cap, "move_unreachable() comes to %s: gc_refs %" PRId64 ", "
                "%s from outside the containers, so it is reachable, and so is everything "
                "it refers to. ", nm, c->outside,
                c->outside == 1 ? "a reference" : "references");
        else
            add(cap, sizeof cap, "move_unreachable() comes to %s: gc_refs 1, set when a "
                "reachable container was found to refer to it, so it is reachable, and so "
                "is everything it refers to. ", nm);
        changes(tr, cap, sizeof cap, true);
        break;
    case GC_TENTATIVE:
        add(cap, sizeof cap, "move_unreachable() comes to %s: gc_refs 0, so only "
            "containers refer to it. One the scan has not come to yet may be reachable, so "
            "%s goes to the unreachable list for now.", nm, nm);
        break;
    case GC_FOUND:
        add(cap, sizeof cap, "The scan has reached the end of the tracked list. ");
        if (s->n)
            add(cap, sizeof cap, "The %" PRId64 " container%s still in the unreachable list "
                "%s garbage.", s->n, s->n == 1 ? "" : "s", s->n == 1 ? "is" : "are");
        else
            add(cap, sizeof cap, "Nothing is unreachable.");
        tr->show_refs = false;
        break;
    case GC_CLEARED:
        /* op may have been freed: its type is read from what was kept */
        add(cap, sizeof cap, "delete_garbage(): %s%s. ", nm,
            strcmp(c->tname, "tuple") == 0 ? " has no clear slot"
                : "'s clear slot drops its references, with a reference of the collector's "
                  "own held meanwhile");
        freed_since(tr, cap, sizeof cap);
        break;
    case GC_KEPT:
        add(cap, sizeof cap, "%s is still alive, so it goes back to the tracked list. "
            "Clearing another container may yet free it.", nm);
        break;
    case GC_END:
        if (tr->ending)
            add(cap, sizeof cap, "The last collection found %" PRId64 ".", s->n);
        else if (s->automatic)
            add(cap, sizeof cap, "The automatic collection found %" PRId64 ".", s->n);
        else
            add(cap, sizeof cap, "gc.collect() returns %" PRId64 ".", s->n);
        break;
    }
    frame(tr, s, cap);
}

void ctrace_begin(CTrace *tr, FILE *out, const Eval *ev)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->ev = ev;
    tracing = tr;
    made = 0;
    object_hook = on_object;
    gc_hook = on_gc;
    fputs("{\"frames\": [\n", out);
}

/* eval_free() has freed the variables' dict, quietly: the hooks do not
   see the interpreter's own objects go. */
void ctrace_ending(CTrace *tr)
{
    tr->ending = true;
    for (int i = 0; i < tr->nobjs; i++)
        if (tr->objs[i].id == 0)
            tr->objs[i].freed = tr->objs[i].drawn_freed = true;
}

void ctrace_end(CTrace *tr)
{
    fputs("\n]}\n", tr->out);
    free(tr->objs);
    object_hook = NULL;
    gc_hook = NULL;
    tracing = NULL;
}

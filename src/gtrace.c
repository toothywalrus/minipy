/* --trace-gc: see gtrace.h. Like the other traces, this file only draws:
 * the evaluator and the objects call it through hooks and do not know what
 * is drawn.
 */
#include <inttypes.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "gtrace.h"
#include "trace.h"

static GTrace *tracing;         /* object_hook has no context argument */

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

static bool is_container(const Object *o)
{
    return is_list(o) || is_tuple(o) || o->type == &Dict_Type;
}

static void on_object(Object *o, bool made)
{
    GTrace *tr = tracing;
    if (made) {
        if (tr->nobjs == tr->cap) {
            tr->cap = tr->cap ? 2 * tr->cap : 64;
            tr->objs = realloc(tr->objs, sizeof *tr->objs * (size_t)tr->cap);
            if (!tr->objs) {
                perror("minipy");
                exit(2);
            }
        }
        tr->objs[tr->nobjs] = (GObj){ .o = o, .id = tr->nobjs + 1, .tname = o->type->name,
                                      .container = is_container(o), .refcnt = -1 };
        tr->nobjs++;
        return;
    }
    /* The newest object at that address: malloc() may have handed the
       address of one freed earlier to a new one. */
    for (int i = tr->nobjs; i-- > 0;)
        if (tr->objs[i].o == o && !tr->objs[i].freed) {
            tr->objs[i].freed = true;
            return;
        }
}

static GObj *live(GTrace *tr, const Object *o)
{
    for (int i = tr->nobjs; i-- > 0;)
        if (tr->objs[i].o == o && !tr->objs[i].freed)
            return &tr->objs[i];
    return NULL;
}

/* The items of a live container, borrowed, in order: a list's and a
   tuple's items, a dict's keys and values alternately. */
static int64_t items_of_container(const Object *o, const Object ***out)
{
    static const Object **buf;
    static int64_t room;
    int64_t n = 0;
    if (is_list(o) || is_tuple(o)) {
        n = is_list(o) ? ((const ListObject *)o)->size : ((const TupleObject *)o)->size;
        Object *const *items = is_list(o) ? ((const ListObject *)o)->items
                                          : ((const TupleObject *)o)->items;
        if (n > room) {
            room = n;
            buf = realloc(buf, sizeof *buf * (size_t)room);
        }
        for (int64_t i = 0; i < n; i++)
            buf[i] = items[i];
    } else {
        int64_t pos = 0;
        Object *k, *v;
        while (dict_next(o, &pos, &k, &v)) {
            if (n + 2 > room) {
                room = 2 * room + 16;
                buf = realloc(buf, sizeof *buf * (size_t)room);
            }
            buf[n++] = k;
            buf[n++] = v;
        }
    }
    if (!buf && room) {
        perror("minipy");
        exit(2);
    }
    *out = buf;
    return n;
}

void gtrace_begin(GTrace *tr, FILE *out, const char *src)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    tracing = tr;
    object_hook = on_object;
    fputs("{\"frames\": [\n", out);
}

static int line_prefix(GTrace *tr, char *buf, size_t size)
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
    if (len > 0 && s[len - 1] == ':')      /* the header of an if or a while */
        len--;
    return snprintf(buf, size, "Line %d, %.*s: ", line, len, s);
}

/* Append to buf, never past size. */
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

/* An item as a field's text: its repr, cut short. */
static void short_repr(Object *o, char *buf, size_t size)
{
    char r[40];
    object_repr(o, r, sizeof r);
    if (strlen(r) > 14)
        strcpy(r + 11, "...");
    snprintf(buf, size, "%s", r);
}

static void frame(GTrace *tr, const Eval *ev, const char *prefix)
{
    int n = tr->nobjs;
    int *from = calloc((size_t)n + 1, sizeof *from);     /* references from containers */
    bool *reach = calloc((size_t)n + 1, sizeof *reach);  /* reachable from a variable */
    int *stack = malloc(sizeof *stack * ((size_t)n + 1));
    if (!from || !reach || !stack) {
        perror("minipy");
        exit(2);
    }
    const Object **items;
    for (int i = 0; i < n; i++) {
        GObj *g = &tr->objs[i];
        if (!g->container || g->freed)
            continue;
        int64_t k = items_of_container(g->o, &items);
        for (int64_t j = 0; j < k; j++) {
            GObj *t = live(tr, items[j]);
            if (t && t->container)
                from[t - tr->objs]++;
        }
    }
    int sp = 0;
    int64_t pos = 0;
    const char *name;
    Object *value;
    while (eval_next_var(ev, &pos, &name, &value)) {
        GObj *t = live(tr, value);
        if (t && t->container && !reach[t - tr->objs]) {
            reach[t - tr->objs] = true;
            stack[sp++] = (int)(t - tr->objs);
        }
    }
    while (sp > 0) {
        GObj *g = &tr->objs[stack[--sp]];
        int64_t k = items_of_container(g->o, &items);
        for (int64_t j = 0; j < k; j++) {
            GObj *t = live(tr, items[j]);
            if (t && t->container && !reach[t - tr->objs]) {
                reach[t - tr->objs] = true;
                stack[sp++] = (int)(t - tr->objs);
            }
        }
    }

    /* The caption: what was made and freed, the counts that changed, and
       what is alive but out of reach. */
    char caption[2000] = "";
    add(caption, sizeof caption, "%s", prefix);
    int made = 0, freed = 0, changed = 0, lost = 0;
    for (int i = 0; i < n; i++) {
        GObj *g = &tr->objs[i];
        if (!g->container)
            continue;
        if (!g->freed && g->refcnt == -1)
            made++;
        else if (g->freed && g->refcnt >= 0)
            freed++;
        else if (!g->freed && g->refcnt != g->o->refcnt)
            changed++;
        if (!g->freed && !reach[i])
            lost++;
    }
    int k = 0;
    for (int i = 0; i < n; i++) {
        GObj *g = &tr->objs[i];
        if (g->container && !g->freed && g->refcnt == -1)
            add(caption, sizeof caption, "%s%s #%d", k++ ? (k == made ? " and " : ", ") : "",
                g->tname, g->id);
    }
    if (made)
        add(caption, sizeof caption, " %s made. ", made == 1 ? "is" : "are");
    k = 0;
    for (int i = 0; i < n; i++) {
        GObj *g = &tr->objs[i];
        if (g->container && !g->freed && g->refcnt >= 0 && g->refcnt != g->o->refcnt)
            add(caption, sizeof caption, "%s%s #%d %" PRId64 " → %" PRId64,
                k++ ? ", " : "Counts: ", g->tname, g->id, g->refcnt, g->o->refcnt);
    }
    if (changed)
        add(caption, sizeof caption, ". ");
    k = 0;
    for (int i = 0; i < n; i++) {
        GObj *g = &tr->objs[i];
        if (g->container && g->freed && g->refcnt >= 0)
            add(caption, sizeof caption, "%s%s #%d", k++ ? (k == freed ? " and " : ", ") : "",
                g->tname, g->id);
    }
    if (freed)
        add(caption, sizeof caption, " %s freed. ", freed == 1 ? "is" : "are");
    if (lost) {
        add(caption, sizeof caption, "No variable reaches ");
        k = 0;
        for (int i = 0; i < n; i++) {
            GObj *g = &tr->objs[i];
            if (g->container && !g->freed && !reach[i])
                add(caption, sizeof caption, "%s%s #%d", k++ ? (k == lost ? " or " : ", ") : "",
                    g->tname, g->id);
        }
        add(caption, sizeof caption, ", yet %s alive: ", lost == 1 ? "it is" : "they are");
        k = 0;
        for (int i = 0; i < n; i++) {
            GObj *g = &tr->objs[i];
            if (!g->container || g->freed || reach[i])
                continue;
            add(caption, sizeof caption, "%s%s #%d's count is %" PRId64 ", ", k++ ? "; " : "",
                g->tname, g->id, g->o->refcnt);
            if (from[i] == g->o->refcnt)
                add(caption, sizeof caption, "%s from ",
                    from[i] == 1 ? "a reference" : "references");
            else
                add(caption, sizeof caption, "%d of it from ", from[i]);
            int m = 0;
            for (int s = 0; s < n; s++) {
                GObj *src = &tr->objs[s];
                if (!src->container || src->freed)
                    continue;
                int64_t c = items_of_container(src->o, &items);
                bool holds = false;
                for (int64_t j = 0; j < c; j++)
                    holds = holds || items[j] == g->o;
                if (holds)
                    add(caption, sizeof caption, "%s%s", m++ ? " and " : "",
                        src == g ? "itself" : "");
                if (holds && src != g)
                    add(caption, sizeof caption, "%s #%d", src->tname, src->id);
            }
        }
        add(caption, sizeof caption, ". Reference counting alone will never free %s.",
            lost == 1 ? "it" : "them");
    }
    if (!made && !freed && !changed && !lost)
        add(caption, sizeof caption, "No container is made, freed or changes its count.");
    size_t len = strlen(caption);
    while (len > 0 && caption[len - 1] == ' ')
        caption[--len] = '\0';

    FILE *out = tr->out;
    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, caption);
    fputs(",\n \"rows\": [{\"label\": \"variables\", \"items\": [", out);
    bool first = true;
    pos = 0;
    while (eval_next_var(ev, &pos, &name, &value)) {
        GObj *t = live(tr, value);
        if (!t || !t->container)
            continue;
        char id[80], to[16];
        snprintf(id, sizeof id, "v-%s", name);
        snprintf(to, sizeof to, "h%d", t->id);
        fputs(first ? "\n  {\"id\": " : ",\n  {\"id\": ", out);
        json_cstr(out, id);
        fputs(", \"title\": ", out);
        json_cstr(out, name);
        fputs(", \"to\": ", out);
        json_cstr(out, to);
        fputs("}", out);
        first = false;
    }
    fputs("]},\n {\"label\": \"lists, tuples and dicts\", \"items\": [", out);
    first = true;
    for (int i = 0; i < n; i++) {
        GObj *g = &tr->objs[i];
        if (!g->container || (g->freed && g->refcnt < 0))
            continue;           /* made and freed between two frames, or
                                   drawn as freed in an earlier one */
        char id[16], title[40], text[80];
        snprintf(id, sizeof id, "h%d", g->id);
        snprintf(title, sizeof title, "%s #%d", g->tname, g->id);
        fputs(first ? "\n  {\"id\": " : ",\n  {\"id\": ", out);
        first = false;
        json_cstr(out, id);
        fputs(", \"title\": ", out);
        json_cstr(out, title);
        if (g->freed) {
            fputs(", \"c\": \"gone\", \"fields\": [", out);
            field(out, true, "freed", NULL, false);
            fputs("]}", out);
            continue;
        }
        fputs(g->refcnt == -1 ? ", \"c\": \"new\"" : !reach[i] ? ", \"c\": \"on\"" : "", out);
        fputs(", \"fields\": [", out);
        snprintf(text, sizeof text, "refcnt %" PRId64, g->o->refcnt);
        field(out, true, text, NULL, g->refcnt >= 0 && g->refcnt != g->o->refcnt);
        bool dict = g->o->type == &Dict_Type;
        int64_t c = items_of_container(g->o, &items);
        for (int64_t j = 0; j < c; j += dict ? 2 : 1) {
            const Object *it = items[dict ? j + 1 : j];
            GObj *t = live(tr, it);
            char lead[60], r[40], to[16];
            if (dict) {
                short_repr((Object *)items[j], r, sizeof r);
                snprintf(lead, sizeof lead, "%s:", r);
            } else {
                snprintf(lead, sizeof lead, "[%" PRId64 "]", j);
            }
            if (t && t->container) {
                snprintf(to, sizeof to, "h%d", t->id);
                field(out, false, lead, to, false);
            } else {
                short_repr((Object *)it, r, sizeof r);
                snprintf(text, sizeof text, "%s %s", lead, r);
                field(out, false, text, NULL, false);
            }
        }
        fputs("]}", out);
    }
    fputs("]}]}", out);

    for (int i = 0; i < n; i++) {
        GObj *g = &tr->objs[i];
        if (g->container)
            g->refcnt = g->freed ? -2 : g->o->refcnt;   /* -2: drawn as freed, or never */
    }
    free(from);
    free(reach);
    free(stack);
}

void gtrace_eval_step(void *ctx, const Eval *ev, const EStep *s)
{
    GTrace *tr = ctx;
    if (s->kind == ESTEP_CALL && s->stmt) {
        if (tr->depth++ == 0)
            tr->stmt = s->stmt;
    } else if (s->kind == ESTEP_RETURN && s->stmt) {
        if (--tr->depth == 0) {
            char prefix[300];
            line_prefix(tr, prefix, sizeof prefix);
            frame(tr, ev, prefix);
        }
    }
}

void gtrace_end(GTrace *tr, const Eval *ev)
{
    frame(tr, ev, ev->error ? "Stopped with an error, and the variables are gone. "
                            : "The program has ended, and the variables are gone. ");
    fputs("\n]}\n", tr->out);
    free(tr->objs);
    object_hook = NULL;
    tracing = NULL;
}

/* --trace-list: see ltrace.h. This file only draws: the list code calls
 * it through list_hook, the objects through object_hook, which it uses to
 * forget a freed object, and the evaluator through its own hook, which
 * says when a statement starts and ends.
 */
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "ltrace.h"
#include "trace.h"

static LTrace *tracing;         /* the hooks have no context argument */

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

static void on_list(const ListStep *s)
{
    LTrace *tr = tracing;
    if (tr->nevents == LTRACE_EVENTS) {
        tr->dropped++;
        return;
    }
    ListStep e = *s;
    /* The object may be freed before the frame is drawn, as a temporary
       list is: keep its size as it is now. */
    if (e.kind == LIST_MADE || e.kind == LIST_POPPED)
        e.old_size = ((const ListObject *)e.list)->size;
    if (e.kind == LIST_RESIZE)
        e.allocated = ((const ListObject *)e.list)->allocated;
    else if (e.kind == TUPLE_MADE)
        e.old_size = ((const TupleObject *)e.list)->size;
    tr->events[tr->nevents++] = e;
}

static void on_object(Object *o, bool made)
{
    LTrace *tr = tracing;
    if (made)
        return;
    for (int i = 0; i < tr->nseen; i++)
        if (tr->seen[i].o == o) {
            free(tr->seen[i].items);
            tr->seen[i] = tr->seen[--tr->nseen];
            return;
        }
}

static const Object *const *items_of_seq(const Object *o, int64_t *size)
{
    if (is_list(o)) {
        *size = ((const ListObject *)o)->size;
        return (const Object *const *)((const ListObject *)o)->items;
    }
    *size = ((const TupleObject *)o)->size;
    return (const Object *const *)((const TupleObject *)o)->items;
}

/* The names that refer to o, joined: "xs, ys"; only the first if first. */
static void names_of(const Eval *ev, const Object *o, char *buf, size_t size, bool first)
{
    size_t n = 0;
    buf[0] = '\0';
    int64_t pos = 0;
    const char *vname;
    Object *value;
    while (n < size && eval_next_var(ev, &pos, &vname, &value))
        if (value == o) {
            n += (size_t)snprintf(buf + n, size - n, "%s%s", n ? ", " : "", vname);
            if (first)
                return;
        }
}

static const char *slots(int64_t n)
{
    return n == 1 ? "slot" : "slots";
}

/* What the statement's list steps did, in words, appended to buf. */
static void describe(LTrace *tr, const Eval *ev, char *buf, size_t size)
{
    size_t n = strlen(buf);
#define SAY(...) (n += n < size ? (size_t)snprintf(buf + n, size - n, __VA_ARGS__) : 0)
    for (int i = 0; i < tr->nevents; i++) {
        const ListStep *s = &tr->events[i];
        char name[64];
        names_of(ev, s->list, name, sizeof name, true);
        const char *who = name[0] ? name : "the new list";
        switch (s->kind) {
        case LIST_MADE: {
            int64_t len = s->old_size;
            if (len == 0)
                SAY("A new empty list: size and allocated are 0, and there is no array. ");
            else
                SAY("A new list of %" PRId64 " item%s, with an array of exactly %" PRId64
                    " %s. ", len, len == 1 ? "" : "s", len, slots(len));
            break;
        }
        case TUPLE_MADE: {
            int64_t len = s->old_size;
            SAY("A new tuple of %" PRId64 " items: one block holds the header and exactly %"
                PRId64 " item pointers. It has no allocated field: Python code cannot add "
                "items to a tuple, so there is no spare room to keep track of. ", len, len);
            break;
        }
        case LIST_RESIZE: {
            int64_t want = s->newsize, had = s->old_allocated;
            int64_t now = s->allocated;
            if (s->exact) {
                SAY("%s has no array yet, so += allocates one of exactly %" PRId64 " %s, "
                    "rounded up to an even number: %" PRId64 ". ", who, want, slots(want), now);
            } else if (want == 0 && s->realloced) {
                SAY("Taking the only item clears %s: its array is freed, and size and "
                    "allocated are 0 again. ", who);
            } else if (want > had) {
                int64_t f = (want + (want >> 3) + 6) & ~(int64_t)3;
                SAY("list_resize(%s, %" PRId64 ") needs %" PRId64 " %s and has %" PRId64
                    ", so it reallocates the array: %" PRId64 " + %" PRId64 " // 8 + 6 = %"
                    PRId64 ", rounded down to a multiple of 4, is %" PRId64 " %s. ",
                    who, want, want, slots(want), had, want, want, want + (want >> 3) + 6,
                    f, slots(f));
                if (f != now)
                    SAY("But the list grows by %" PRId64 " at once, more than the %" PRId64
                        " spare slots that would leave, so it takes %" PRId64 " rounded up to a "
                        "multiple of 4 instead: %" PRId64 ". ", want - s->old_size, f - want,
                        want, now);
            } else if (s->realloced) {
                SAY("list_resize(%s, %" PRId64 ") finds %" PRId64 " slots, more than twice "
                    "what it needs, and reallocates the array down to %" PRId64 ". ",
                    who, want, had, now);
            } else if (want >= s->old_size) {
                SAY("list_resize(%s, %" PRId64 ") finds %" PRId64 " %s, enough, so it only "
                    "sets size to %" PRId64 ". ", who, want, had, slots(had), want);
            } else if (had <= 32) {
                SAY("list_resize(%s, %" PRId64 ") sets size to %" PRId64 " and keeps all %"
                    PRId64 " slots: an array of 32 slots or fewer is not shrunk. ",
                    who, want, want, had);
            } else {
                SAY("list_resize(%s, %" PRId64 ") sets size to %" PRId64 " and keeps all %"
                    PRId64 " slots: they are not more than twice what it needs. ",
                    who, want, want, had);
            }
            break;
        }
        case LIST_APPENDED:
            SAY("append() stores the item in slot %" PRId64 ". ", s->index);
            break;
        case LIST_POPPED:
            if (s->index == s->old_size - 1)
                SAY("pop() takes the item out of the last slot, %" PRId64 ". ", s->index);
            else
                SAY("pop() takes the item out of slot %" PRId64 " and moves the ones after it "
                    "down a slot. ", s->index);
            break;
        }
    }
    if (tr->dropped)
        SAY("Then %d more list step%s, not described here. ", tr->dropped,
            tr->dropped == 1 ? "" : "s");
#undef SAY
    if (n > 0 && n < size && buf[n - 1] == ' ')
        buf[n - 1] = '\0';
}

/* "Line 2, xs.append(10): " */
static int line_prefix(LTrace *tr, char *buf, size_t size)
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

static LSeen *seen_of(LTrace *tr, const Object *o)
{
    for (int i = 0; i < tr->nseen; i++)
        if (tr->seen[i].o == o)
            return &tr->seen[i];
    return NULL;
}

static bool reallocated(LTrace *tr, const Object *o)
{
    for (int i = 0; i < tr->nevents; i++)
        if (tr->events[i].list == o && tr->events[i].kind == LIST_RESIZE &&
            tr->events[i].realloced)
            return true;
    return false;
}

static void field(FILE *out, bool first, const char *n, int64_t v, bool changed)
{
    fprintf(out, "%s{\"n\": \"%s\", \"v\": \"%" PRId64 "\"%s}", first ? "" : ", ", n, v,
            changed ? ", \"c\": \"new\"" : "");
}

/* A row for a list or tuple: label, sub, fields, then a cell per slot. */
static void row(LTrace *tr, const Eval *ev, const Object *o, bool first)
{
    FILE *out = tr->out;
    LSeen *was = seen_of(tr, o);
    char names[128];
    names_of(ev, o, names, sizeof names, false);
    int64_t size, allocated;
    const Object *const *items = items_of_seq(o, &size);
    bool list = is_list(o);
    allocated = list ? ((const ListObject *)o)->allocated : size;
    fputs(first ? "{\"label\": " : ",\n   {\"label\": ", out);
    json_cstr(out, names);
    fprintf(out, ", \"sub\": \"%s\", \"inline\": %s, \"fields\": [", o->type->name,
            list ? "false" : "true");
    field(out, true, "refcnt", o->refcnt, was && was->refcnt != o->refcnt);
    fprintf(out, ", {\"n\": \"type\", \"v\": \"%s\"}", o->type->name);
    field(out, false, "size", size, !was || was->size != size);
    if (list) {
        field(out, false, "allocated", allocated, !was || was->allocated != allocated);
        fprintf(out, ", {\"n\": \"items\", \"v\": \"%s\"%s}", items ? "\xe2\x86\x93" : "NULL",
                !was || reallocated(tr, o) ? ", \"c\": \"new\"" : "");
    } else {
        field(out, false, "hash", ((const TupleObject *)o)->hash, false);
    }
    fputs("], \"cells\": [", out);
    for (int64_t i = 0; i < allocated; i++) {
        fputs(i ? ", " : "", out);
        if (i >= size) {
            fputs("{\"t\": \"\", \"c\": \"spare\"}", out);
            continue;
        }
        char *r = object_repr_alloc((Object *)items[i]);
        char text[16];
        if (r && strlen(r) > 7)
            snprintf(text, sizeof text, "%.6s\xe2\x80\xa6", r);
        else
            snprintf(text, sizeof text, "%s", r ? r : "?");
        free(r);
        fputs("{\"t\": ", out);
        json_cstr(out, text);
        bool changed = !was || i >= was->size || was->items[i] != items[i];
        fputs(changed ? ", \"c\": \"new\"}" : "}", out);
    }
    fputs("]}", out);
    if (!was) {
        if (tr->nseen == LTRACE_OBJECTS)
            return;
        was = &tr->seen[tr->nseen++];
        was->items = NULL;
    }
    was->o = o;
    was->size = size;
    was->allocated = allocated;
    was->refcnt = o->refcnt;
    free(was->items);
    was->items = malloc((size_t)(size ? size : 1) * sizeof *was->items);
    if (was->items && size)
        memcpy(was->items, items, (size_t)size * sizeof *items);
}

static void frame(LTrace *tr, const Eval *ev)
{
    char caption[1500];
    bool assign = tr->stmt->kind == Assign_kind || tr->stmt->kind == AugAssign_kind;
    if (tr->nevents == 0 && !assign)
        return;                 /* nothing to show: print(), say */
    int n = line_prefix(tr, caption, sizeof caption);
    if (tr->nevents > 0)
        describe(tr, ev, caption, sizeof caption);
    else
        snprintf(caption + n, sizeof caption - (size_t)n, "No list or tuple is made or "
                 "changed: the name now refers to an object that already exists, and that "
                 "object's refcnt went up by one.");
    FILE *out = tr->out;
    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, caption);
    fputs(",\n \"rows\": [", out);
    bool first = true;
    const Object *drawn[64];    /* objects drawn already: another name for one is skipped */
    int ndrawn = 0;
    int64_t pos = 0;
    const char *vname;
    Object *value;
    while (eval_next_var(ev, &pos, &vname, &value)) {
        const Object *o = value;
        if (!o || !(is_list(o) || is_tuple(o)))
            continue;
        bool seen = false;
        for (int j = 0; j < ndrawn; j++)
            seen = seen || drawn[j] == o;
        if (seen || ndrawn == 64)
            continue;
        drawn[ndrawn++] = o;
        row(tr, ev, o, first);
        first = false;
    }
    fputs("]}", out);
}

void ltrace_begin(LTrace *tr, FILE *out, const char *src)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    tracing = tr;
    list_hook = on_list;
    object_hook = on_object;
    fputs("{\"frames\": [\n", out);
}

void ltrace_eval_step(void *ctx, const Eval *ev, const EStep *s)
{
    LTrace *tr = ctx;
    if (s->kind == ESTEP_CALL && s->stmt) {
        if (tr->depth++ == 0) {
            tr->stmt = s->stmt;
            tr->nevents = tr->dropped = 0;
        }
    } else if (s->kind == ESTEP_RETURN && s->stmt) {
        if (--tr->depth == 0)
            frame(tr, ev);
    }
}

void ltrace_end(LTrace *tr, const Eval *ev)
{
    (void)ev;
    fputs("\n]}\n", tr->out);
    for (int i = 0; i < tr->nseen; i++)
        free(tr->seen[i].items);
    list_hook = NULL;
    object_hook = NULL;
    tracing = NULL;
}

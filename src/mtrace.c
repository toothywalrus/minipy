/* --trace-dict: see mtrace.h. This file only draws: the dict code calls
 * it through dict_hook, the objects through object_hook, which it uses to
 * forget a freed dict, and the evaluator through its own hook, which says
 * when a statement starts and ends.
 */
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "mtrace.h"
#include "trace.h"

static MTrace *tracing;         /* the hooks have no context argument */

static void json_cstr(FILE *out, const char *s) { json_str(out, s, (int)strlen(s)); }

/* repr(o), cut to fit in size bytes with an ellipsis. */
static void short_repr(const Object *o, char *buf, size_t size, size_t max_chars)
{
    char *r = object_repr_alloc((Object *)o);
    if (!r) {
        snprintf(buf, size, "?");
        err_take();
        return;
    }
    size_t chars = 0, i = 0;
    for (; r[i]; i++)
        if (((unsigned char)r[i] & 0xC0) != 0x80 && ++chars > max_chars)
            break;
    if (r[i])
        snprintf(buf, size, "%.*s\xe2\x80\xa6", (int)i, r);
    else
        snprintf(buf, size, "%s", r);
    free(r);
}

static void on_dict(const DictStep *s)
{
    MTrace *tr = tracing;
    if (tr->globals && s->dict != tr->globals)
        return;
    if (tr->nevents == MTRACE_EVENTS) {
        tr->dropped++;
        return;
    }
    MEvent *e = &tr->events[tr->nevents++];
    e->step = *s;
    /* What the captions need from the dict is read now: it may be freed
       before the statement ends. */
    const DictKeys *keys = ((const DictObject *)s->dict)->keys;
    e->log2 = keys ? keys->log2_size : 0;
    e->key[0] = '\0';
    if (s->key)
        short_repr(s->key, e->key, sizeof e->key, 12);
    /* The entries a search passed are read now: a resize may free them. */
    const DictKeys *k = ((const DictObject *)s->dict)->keys;
    for (int i = 0; i < s->nprobes && i < DICT_PROBES; i++) {
        e->entry_keys[i][0] = '\0';
        if (s->held[i] >= 0 && k && dict_entries((DictKeys *)k)[s->held[i]].key)
            short_repr(dict_entries((DictKeys *)k)[s->held[i]].key, e->entry_keys[i],
                       sizeof e->entry_keys[i], 12);
    }
}

static void forget(MSeen *m)
{
    free(m->indices);
    free(m->keys);
    free(m->values);
}

static void on_object(Object *o, bool made)
{
    MTrace *tr = tracing;
    if (made)
        return;
    for (int i = 0; i < tr->nevents; i++)      /* its steps stay in the caption */
        if (tr->events[i].step.dict == o)
            tr->events[i].step.dict = NULL;
    for (int i = 0; i < tr->nseen; i++)
        if (tr->seen[i].o == o) {
            forget(&tr->seen[i]);
            tr->seen[i] = tr->seen[--tr->nseen];
            return;
        }
}

/* The names that refer to o, joined: "d, e"; only the first if first. */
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

/* A hash as the figure shows it: in full if short, else its last hex
   digits, which are the ones a small table uses. */
static void hash_text(char *buf, size_t size, int64_t h)
{
    if (h > -100000 && h < 100000)
        snprintf(buf, size, "%" PRId64, h);
    else
        snprintf(buf, size, "0x\xe2\x80\xa6%04" PRIx64, (uint64_t)h & 0xffff);
}

static bool small_hash(int64_t h)
{
    return h > -100000 && h < 100000;
}

#define SAY(...) (n += n < size ? (size_t)snprintf(buf + n, size - n, __VA_ARGS__) : 0)

/* What slot i of a search held, appended to buf. */
static size_t held_text(char *buf, size_t size, size_t n, const MEvent *e, int i)
{
    int64_t h = e->step.held[i];
    if (h == DKIX_EMPTY)
        SAY("empty");
    else if (h == DKIX_DUMMY)
        SAY("a dummy");
    else
        SAY("entry %" PRId64 ", key %s", h, e->entry_keys[i]);
    return n;
}

/* The slots a search or find_empty_slot() looked at, as a sentence or
   two: where it started, and each step after. */
static size_t probes_text(char *buf, size_t size, size_t n, const MEvent *e, int log2_size,
                          bool search)
{
    const DictStep *s = &e->step;
    int64_t mask = ((int64_t)1 << log2_size) - 1;
    char h[40];
    hash_text(h, sizeof h, s->hash);
    for (int i = 0; i < s->nprobes && i < DICT_PROBES; i++) {
        if (i == 0) {
            const char *who = search ? "the search" : "find_empty_slot()";
            if (!search)
                SAY("In the new table, ");
            if (search && small_hash(s->hash))
                SAY("hash(%s) is %s, so %s starts at slot %s & %" PRId64 " = %" PRId64 ": ",
                    e->key, h, who, h, mask, s->slots[0]);
            else if (search)
                SAY("hash(%s) ends in %s, so %s starts at slot hash & %" PRId64 " = %" PRId64
                    ": ", e->key, h, who, mask, s->slots[0]);
            else if (small_hash(s->hash))
                SAY("%s starts at slot %s & %" PRId64 " = %" PRId64 ": ", who, h, mask,
                    s->slots[0]);
            else
                SAY("%s starts at slot hash & %" PRId64 " = %" PRId64 ": ", who, mask,
                    s->slots[0]);
        } else {
            uint64_t perturb = (uint64_t)s->hash >> (5 * (i < 13 ? i : 12));
            if (perturb < 100000)
                SAY(" Next, (5 \xc3\x97 %" PRId64 " + 1 + %" PRIu64 ") & %" PRId64 " = %" PRId64
                    ": ", s->slots[i - 1], perturb, mask, s->slots[i]);
            else
                SAY(" Next, (5 \xc3\x97 %" PRId64 " + 1 + perturb) & %" PRId64 " = %" PRId64 ": ",
                    s->slots[i - 1], mask, s->slots[i]);
        }
        n = held_text(buf, size, n, e, i);
        bool last = i == s->nprobes - 1;
        if (search && s->held[i] >= 0)
            SAY(last && s->found >= 0 ? ", the key." : ", not it.");
        else
            SAY(".");
    }
    if (s->nprobes > DICT_PROBES)
        SAY(" And %d more slots, the last of them %s.", s->nprobes - DICT_PROBES,
            search && s->found >= 0 ? "the key" : s->last_held == DKIX_DUMMY ? "a dummy"
                                                                             : "empty");
    return n;
}

/* What the statement's dict steps did, in words, appended to buf. */
static void describe(MTrace *tr, char *buf, size_t size)
{
    size_t n = strlen(buf);
    for (int i = 0; i < tr->nevents; i++) {
        const MEvent *e = &tr->events[i];
        const DictStep *s = &e->step;
        if (i)
            SAY(" ");
        switch (s->kind) {
        case DICT_MADE:
            if (s->log2_size)
                SAY("A new dict for a display of more than 5 items gets a table up front: "
                    "%d slots, room for %d entries.", 1 << s->log2_size,
                    (2 << s->log2_size) / 3);
            else
                SAY("A new dict, with no table yet: keys is NULL until the first key "
                    "arrives.");
            break;
        case DICT_LOOKUP: {
            int log2 = e->log2;
            if (s->nprobes == 0) {
                SAY("The dict has no table, so %s is not in it.", e->key);
                break;
            }
            n = probes_text(buf, size, n, e, log2, true);
            if (s->found < 0)
                SAY(" So %s is not in the dict.", e->key);
            break;
        }
        case DICT_RESIZE:
            if (s->old_log2 == 0)
                SAY("To add it, the dict gets a table of 8 slots, with room for 5 entries.");
            else
                SAY("No entry is left to append (usable is 0), so the table is rebuilt for "
                    "used \xc3\x97 3 = %" PRId64 ": the smallest power of two that is at "
                    "least that, and 8, is %d slots, with room for %d entries. The %" PRId64
                    " live entries are copied in order, deleted ones left behind, and each "
                    "gets a slot again from its hash.", s->used * 3, 1 << s->log2_size,
                    (2 << s->log2_size) / 3, s->used);
            break;
        case DICT_INSERT: {
            /* The search before it, and whether the table was rebuilt since. */
            const DictStep *look = NULL;
            bool resized = false;
            for (int j = i - 1; j >= 0 && !look; j--) {
                const DictStep *p = &tr->events[j].step;
                if (p->kind == DICT_RESIZE && p->dict == s->dict)
                    resized = true;
                else if (p->kind == DICT_LOOKUP && p->dict == s->dict)
                    look = p;
            }
            if (resized || !look) {
                n = probes_text(buf, size, n, e, e->log2, false);
                SAY(" ");
            } else if (look->slot == s->slot) {
                SAY("That is the first slot on the path with no entry in it, so ");
            } else {
                SAY("find_empty_slot() follows the same path, and stops at the first slot "
                    "with no entry in it: slot %" PRId64 ", %s. So ", s->slot,
                    s->last_held == DKIX_DUMMY ? "a dummy" : "empty");
            }
            SAY("%s becomes entry %" PRId64 ", and slot %" PRId64 " gets %" PRId64 ".",
                e->key, s->found, s->slot, s->found);
            break;
        }
        case DICT_REPLACE:
            SAY("Entry %" PRId64 " keeps its key; its value is replaced, and the reference "
                "to the old value given back.", s->found);
            break;
        case DICT_DELETE:
            SAY("Slot %" PRId64 " becomes a dummy, so that a search passing through it "
                "goes on, and entry %" PRId64 "'s key and value are cleared. usable "
                "stays as it was: the entry is not reused.", s->slot, s->found);
            break;
        }
    }
    if (tr->dropped)
        SAY(" Then %d more dict step%s, not described here.", tr->dropped,
            tr->dropped == 1 ? "" : "s");
}
#undef SAY

/* "Line 2, d[5] = "five": " */
static int line_prefix(MTrace *tr, char *buf, size_t size)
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
    return snprintf(buf, size, "Line %d, %.*s: ", line, len, s);
}

static MSeen *seen_of(MTrace *tr, const Object *o)
{
    for (int i = 0; i < tr->nseen; i++)
        if (tr->seen[i].o == o)
            return &tr->seen[i];
    return NULL;
}

/* Whether this statement's steps looked at slot i of d. */
static bool probed(MTrace *tr, const Object *d, int64_t slot)
{
    for (int i = 0; i < tr->nevents; i++) {
        const DictStep *s = &tr->events[i].step;
        if (!s->dict || s->dict != d || s->kind == DICT_MADE || s->kind == DICT_RESIZE)
            continue;
        bool after_resize = false;      /* a search in a table since replaced */
        for (int j = i + 1; j < tr->nevents; j++)
            if (tr->events[j].step.kind == DICT_RESIZE && tr->events[j].step.dict == d)
                after_resize = true;
        if (after_resize)
            continue;
        for (int j = 0; j < s->nprobes && j < DICT_PROBES; j++)
            if (s->slots[j] == slot)
                return true;
    }
    return false;
}

static void field(FILE *out, bool first, const char *n, const char *v, bool changed)
{
    fprintf(out, "%s{\"n\": \"%s\", \"v\": ", first ? "" : ", ", n);
    json_cstr(out, v);
    fputs(changed ? ", \"c\": \"new\"}" : "}", out);
}

static void ifield(FILE *out, bool first, const char *n, int64_t v, bool changed)
{
    char t[24];
    snprintf(t, sizeof t, "%" PRId64, v);
    field(out, first, n, t, changed);
}

/* A row for a dict: label, its header, its keys object's header, the
   slots and the entries. */
static void row(MTrace *tr, const Eval *ev, const Object *o, bool first)
{
    FILE *out = tr->out;
    const DictObject *d = (const DictObject *)o;
    DictKeys *k = d->keys;
    MSeen *was = seen_of(tr, o);
    bool new_table = !was || (k ? k->log2_size : 0) != was->log2_size;
    char names[128];
    names_of(ev, o, names, sizeof names, false);
    fputs(first ? "{\"label\": " : ",\n   {\"label\": ", out);
    json_cstr(out, tr->globals ? "globals" : names);
    fputs(", \"sub\": \"dict\", \"fields\": [", out);
    ifield(out, true, "refcnt", o->refcnt, was && was->refcnt != o->refcnt);
    fputs(", {\"n\": \"type\", \"v\": \"dict\"}", out);
    ifield(out, false, "used", d->used, !was || was->used != d->used);
    field(out, false, "keys", k ? "\xe2\x86\x93" : "NULL", new_table);
    fputs("]", out);
    int64_t size = k ? (int64_t)1 << k->log2_size : 0;
    if (k) {
        fputs(", \"kfields\": [", out);
        ifield(out, true, "log2_size", k->log2_size, new_table);
        ifield(out, false, "usable", k->usable, !was || new_table || was->usable != k->usable);
        ifield(out, false, "nentries", k->nentries,
               !was || new_table || was->nentries != k->nentries);
        fputs("], \"slots\": [", out);
        for (int64_t i = 0; i < size; i++) {
            int64_t ix = dict_slot(k, (size_t)i);
            char t[16];
            if (ix == DKIX_EMPTY)
                t[0] = '\0';
            else if (ix == DKIX_DUMMY)
                snprintf(t, sizeof t, "dummy");
            else
                snprintf(t, sizeof t, "%" PRId64, ix);
            bool changed = new_table || was->indices[i] != ix;
            bool on = probed(tr, o, i);
            fputs(i ? ", {\"t\": " : "{\"t\": ", out);
            json_cstr(out, t);
            if (changed || on || ix == DKIX_DUMMY)
                fprintf(out, ", \"c\": \"%s%s%s\"", changed ? "new" : "", changed && on ? " " : "",
                        on ? "on" : ix == DKIX_DUMMY && !changed ? "gone" : "");
            fputs("}", out);
        }
        fputs("], \"entries\": [", out);
        DictEntry *ep = dict_entries(k);
        int64_t total = k->nentries + k->usable;
        for (int64_t i = 0; i < total; i++) {
            fputs(i ? ", " : "", out);
            if (i >= k->nentries) {
                fputs("{\"c\": \"spare\"}", out);
                continue;
            }
            char h[40] = "", kt[32] = "NULL", vt[32] = "NULL";
            if (ep[i].key) {
                hash_text(h, sizeof h, ep[i].hash);
                short_repr(ep[i].key, kt, sizeof kt, 9);
                short_repr(ep[i].value, vt, sizeof vt, 9);
            }
            bool changed = new_table || i >= was->nentries || was->keys[i] != ep[i].key ||
                           was->values[i] != ep[i].value;
            fputs("{\"h\": ", out);
            json_cstr(out, h);
            fputs(", \"k\": ", out);
            json_cstr(out, kt);
            fputs(", \"v\": ", out);
            json_cstr(out, vt);
            if (changed || !ep[i].key)
                fprintf(out, ", \"c\": \"%s\"", !ep[i].key ? (changed ? "new gone" : "gone")
                                                           : "new");
            fputs("}", out);
        }
        fputs("]", out);
    }
    fputs("}", out);
    if (!was) {
        if (tr->nseen == MTRACE_OBJECTS)
            return;
        was = &tr->seen[tr->nseen++];
        memset(was, 0, sizeof *was);
    }
    forget(was);
    was->o = o;
    was->used = d->used;
    was->refcnt = o->refcnt;
    was->log2_size = k ? k->log2_size : 0;
    was->nentries = k ? k->nentries : 0;
    was->usable = k ? k->usable : 0;
    was->indices = malloc(sizeof *was->indices * (size_t)(size ? size : 1));
    was->keys = malloc(sizeof *was->keys * (size_t)(was->nentries ? was->nentries : 1));
    was->values = malloc(sizeof *was->values * (size_t)(was->nentries ? was->nentries : 1));
    if (!was->indices || !was->keys || !was->values) {
        perror("minipy");
        exit(2);
    }
    for (int64_t i = 0; i < size; i++)
        was->indices[i] = dict_slot(k, (size_t)i);
    for (int64_t i = 0; i < was->nentries; i++) {
        was->keys[i] = dict_entries(k)[i].key;
        was->values[i] = dict_entries(k)[i].value;
    }
}

static void frame(MTrace *tr, const Eval *ev)
{
    char caption[3000];
    bool assign = tr->stmt->kind == Assign_kind || tr->stmt->kind == AugAssign_kind;
    if (tr->nevents == 0 && !assign)
        return;                 /* nothing to show: print(), say */
    int n = line_prefix(tr, caption, sizeof caption);
    if (tr->nevents > 0)
        describe(tr, caption, sizeof caption);
    else
        snprintf(caption + n, sizeof caption - (size_t)n, "No dict is made, read or "
                 "changed.");
    FILE *out = tr->out;
    fputs(tr->frames++ ? ",\n" : "", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, caption);
    fputs(",\n \"rows\": [", out);
    bool first = true;
    if (tr->globals) {
        row(tr, ev, tr->globals, true);
        fputs("]}", out);
        return;
    }
    const Object *drawn[64];    /* objects drawn already: another name for one is skipped */
    int ndrawn = 0;
    int64_t pos = 0;
    const char *vname;
    Object *value;
    while (eval_next_var(ev, &pos, &vname, &value)) {
        const Object *o = value;
        if (!o || o->type != &Dict_Type)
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

void mtrace_begin(MTrace *tr, FILE *out, const char *src)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    tracing = tr;
    dict_hook = on_dict;
    object_hook = on_object;
    fputs("{\"frames\": [\n", out);
}

void mtrace_begin_names(MTrace *tr, FILE *out, const char *src, const Eval *ev)
{
    mtrace_begin(tr, out, src);
    tr->globals = ev->globals;
}

void mtrace_eval_step(void *ctx, const Eval *ev, const EStep *s)
{
    MTrace *tr = ctx;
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

void mtrace_end(MTrace *tr, const Eval *ev)
{
    (void)ev;
    fputs("\n]}\n", tr->out);
    for (int i = 0; i < tr->nseen; i++)
        forget(&tr->seen[i]);
    dict_hook = NULL;
    object_hook = NULL;
    tracing = NULL;
}

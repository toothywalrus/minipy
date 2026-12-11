/* --trace-pool: see pooltrace.h. Like the other traces, this file only
 * draws: the allocator calls it through alloc_hook, and it reads the
 * pools themselves when it draws a frame.
 */
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "gc.h"
#include "pooltrace.h"
#include "trace.h"

#define MAX_POOLS 16
#define MAX_EVENTS 256

struct PoolSeen {
    const Pool *pool;
    int index;
    char label[48];
};

typedef struct {
    AllocStep step;
} Event;

static ATrace *tracing;         /* the hook has no context argument */
static Event events[MAX_EVENTS];
static int nevents;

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

static void on_alloc(const AllocStep *s)
{
    if (nevents < MAX_EVENTS)
        events[nevents++] = (Event){ *s };
    if (s->freed)
        tracing->freed++;
    else
        tracing->handed++;
}

/* The object in a block in use: an int, float or str starts the block; a
   container starts after its GCHead. */
static Object *object_in(const Pool *pool, int index)
{
    uint8_t *block = (uint8_t *)pool + POOL_OVERHEAD + (size_t)index * INDEX2SIZE(pool->szidx);
    Object *o = (Object *)block;
    if (o->type == &Int_Type || o->type == &Float_Type || o->type == &Str_Type)
        return o;
    return FROM_GC((GCHead *)block);
}

static void label_of(ATrace *tr, const Pool *pool, int index, char *buf, size_t size)
{
    Object *o = object_in(pool, index);
    if (o == tr->ev->globals) {
        snprintf(buf, size, "the variables' dict");
        return;
    }
    char r[40];
    void (*hook)(const AllocStep *) = alloc_hook;
    alloc_hook = NULL;          /* repr may allocate: not the program's */
    object_repr(o, r, sizeof r);
    alloc_hook = hook;
    if (strlen(r) > 20)
        strcpy(r + 17, "...");
    snprintf(buf, size, "%s %s", o->type->name, r);
}

static bool on_free_list(const int *free, int nfree, int index)
{
    for (int i = 0; i < nfree; i++)
        if (free[i] == index)
            return true;
    return false;
}

static const struct PoolSeen *seen_at(const ATrace *tr, const Pool *pool, int index)
{
    for (int i = 0; i < tr->nseen; i++)
        if (tr->seen[i].pool == pool && tr->seen[i].index == index)
            return &tr->seen[i];
    return NULL;
}

/* The block's last step in this statement, if it had one. */
static const Event *last_event(const Pool *pool, int index)
{
    for (int i = nevents; i-- > 0;)
        if (events[i].step.pool == pool && events[i].step.index == index)
            return &events[i];
    return NULL;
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

static void line_prefix(ATrace *tr, char *buf, size_t size)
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

static void frame(ATrace *tr, char *cap, size_t capsize)
{
    FILE *out = tr->out;
    const Pool *pools[MAX_POOLS];
    int npools = pools_in_use(pools, MAX_POOLS);
    struct PoolSeen *now = NULL;
    int nnow = 0, nowcap = 0;
    int made = 0;

    /* The blocks in use now, and the caption's account of the changes. */
    for (int p = 0; p < npools; p++) {
        const Pool *pool = pools[p];
        int cut = (int)((pool->nextoffset - POOL_OVERHEAD) / INDEX2SIZE(pool->szidx));
        int free[1100];
        int nfree = pool_free_list(pool, free, 1100);
        for (int i = 0; i < cut; i++) {
            if (on_free_list(free, nfree, i))
                continue;
            if (nnow == nowcap) {
                nowcap = nowcap ? 2 * nowcap : 64;
                now = realloc(now, sizeof *now * (size_t)nowcap);
                if (!now) {
                    perror("minipy");
                    exit(2);
                }
            }
            struct PoolSeen *b = &now[nnow++];
            b->pool = pool;
            b->index = i;
            label_of(tr, pool, i, b->label, sizeof b->label);
            const struct PoolSeen *before = seen_at(tr, pool, i);
            if (tr->frames > 0 && (!before || strcmp(before->label, b->label) != 0)) {
                const Event *e = last_event(pool, i);
                made++;
                add(cap, capsize, "Block %d of the %zu-byte pool now holds %s%s. ", i,
                    INDEX2SIZE(pool->szidx), b->label,
                    !e ? "" : e->step.new_pool ? ": the first block of a new pool"
                    : e->step.fresh ? ", a block not used before" : ", taken from the free list");
            }
        }
    }
    for (int i = 0; i < tr->nseen; i++) {
        const struct PoolSeen *s = &tr->seen[i];
        bool still = false;
        for (int j = 0; j < nnow && !still; j++)
            still = now[j].pool == s->pool && now[j].index == s->index &&
                    strcmp(now[j].label, s->label) == 0;
        if (!still) {
            add(cap, capsize, "%s is freed: block %d of the %zu-byte pool goes on its free list. ",
                s->label, s->index, INDEX2SIZE(s->pool->szidx));
        }
    }
    int temporaries = tr->handed - made;
    if (tr->frames > 0 && temporaries > 0)
        add(cap, capsize, "%d more block%s handed out and given back within the statement. ",
            temporaries, temporaries == 1 ? " was" : "s were");

    if (tr->frames++)
        fputs(",\n", out);
    fputs("{\"caption\": ", out);
    json_cstr(out, cap);
    fputs(",\n \"blocks\": [", out);
    char text[400];
    snprintf(text, sizeof text, "%lld arena%s of 1 MiB; %d pool%s of 16 KiB in use",
             (long long)(alloc_stats.arenas - alloc_stats.arenas_freed),
             alloc_stats.arenas - alloc_stats.arenas_freed == 1 ? "" : "s",
             npools, npools == 1 ? "" : "s");
    fputs("{\"label\": \"memory\", \"row\": [], \"text\": ", out);
    json_cstr(out, text);
    fputs("}", out);
    for (int p = 0; p < npools; p++) {
        const Pool *pool = pools[p];
        size_t size = INDEX2SIZE(pool->szidx);
        int total = (int)((POOL_SIZE - POOL_OVERHEAD) / size);
        int cut = (int)((pool->nextoffset - POOL_OVERHEAD) / size);
        int free[1100];
        int nfree = pool_free_list(pool, free, 1100);
        snprintf(text, sizeof text, "pool of %zu-byte blocks: %u of %d in use", size,
                 pool->count, total);
        fputs(",\n  {\"label\": ", out);
        json_cstr(out, text);
        fputs(", \"row\": [", out);
        bool first = true;
        for (int i = 0; i < cut; i++) {
            char t[64];
            if (on_free_list(free, nfree, i)) {
                const struct PoolSeen *before = seen_at(tr, pool, i);
                snprintf(t, sizeof t, "%d: free", i);
                cell(out, &first, t, before ? "gone" : NULL);
                continue;
            }
            const struct PoolSeen *b = NULL;
            for (int j = 0; j < nnow && !b; j++)
                if (now[j].pool == pool && now[j].index == i)
                    b = &now[j];
            const struct PoolSeen *before = seen_at(tr, pool, i);
            snprintf(t, sizeof t, "%d: %s", i, b->label);
            cell(out, &first, t,
                 tr->frames > 1 && (!before || strcmp(before->label, b->label) != 0) ? "new" : NULL);
        }
        text[0] = '\0';
        if (nfree) {
            add(text, sizeof text, "free list:");
            for (int i = 0; i < nfree; i++)
                add(text, sizeof text, "%s %d", i ? "," : "", free[i]);
            add(text, sizeof text, ". ");
        } else {
            add(text, sizeof text, "free list: empty, the pool is full. ");
        }
        int untouched = total - cut;
        if (untouched > 0)
            add(text, sizeof text, "Not cut yet: blocks %d to %d.", cut, total - 1);
        fputs("], \"text\": ", out);
        json_cstr(out, text);
        fputs("}", out);
    }
    fputs("]}", out);

    free(tr->seen);
    tr->seen = now;
    tr->nseen = nnow;
    tr->seen_cap = nowcap;
    nevents = 0;
    tr->handed = tr->freed = 0;
}

void atrace_begin(ATrace *tr, FILE *out, const char *src, const Eval *ev)
{
    memset(tr, 0, sizeof *tr);
    tr->out = out;
    tr->src = src;
    tr->ev = ev;
    tracing = tr;
    nevents = 0;
    alloc_hook = on_alloc;
    fputs("{\"frames\": [\n", out);
    char cap[200] = "Before the program: the blocks minipy has handed out already, "
                    "for the variables' dict and the names' strs. ";
    frame(tr, cap, sizeof cap);
}

void atrace_eval_step(void *ctx, const Eval *ev, const EStep *s)
{
    ATrace *tr = ctx;
    (void)ev;
    if (s->kind == ESTEP_CALL && s->stmt) {
        if (tr->depth++ == 0)
            tr->stmt = s->stmt;
    } else if (s->kind == ESTEP_RETURN && s->stmt) {
        if (--tr->depth == 0) {
            char cap[2000];
            line_prefix(tr, cap, sizeof cap);
            frame(tr, cap, sizeof cap);
        }
    }
}

void atrace_end(ATrace *tr)
{
    fputs("\n]}\n", tr->out);
    free(tr->seen);
    alloc_hook = NULL;
    tracing = NULL;
}

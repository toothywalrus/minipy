/* The object allocator: see obmalloc.h. The structure is CPython's
 * pymalloc (Objects/obmalloc.c), with less bookkeeping: arenas, cut into
 * pools, cut into blocks of one size class each.
 */
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "obmalloc.h"

AllocStats alloc_stats;
void (*alloc_hook)(const AllocStep *step);

/* Under AddressSanitizer, a block on a free list is poisoned: reading or
   writing it is reported, as a use after free would be with malloc(),
   until the block is handed out again. The allocator itself unpoisons a
   free block before it reads the link to the next one. */
#if defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define MINIPY_ASAN 1
#  endif
#endif
#if defined(__SANITIZE_ADDRESS__)
#  define MINIPY_ASAN 1
#endif
#ifdef MINIPY_ASAN
#  include <sanitizer/asan_interface.h>
#  define POISON(p, n) ASAN_POISON_MEMORY_REGION((p), (n))
#  define UNPOISON(p, n) ASAN_UNPOISON_MEMORY_REGION((p), (n))
#else
#  define POISON(p, n) ((void)(p), (void)(n))
#  define UNPOISON(p, n) ((void)(p), (void)(n))
#endif

struct ArenaObject {
    uint8_t *base;              /* ARENA_SIZE bytes, aligned to ARENA_SIZE */
    uint32_t nfreepools;        /* pools on freepools, and never cut */
    uint32_t ncut;              /* pools cut so far, from the start */
    Pool *freepools;            /* pools whose blocks were all freed */
    ArenaObject *next, *prev;   /* every arena, newest first */
};

static Pool *usedpools[NB_SMALL_SIZE_CLASSES];  /* pools with a free block */
static ArenaObject *arenas;
static int mode = -1;           /* -1: MINIPY_MALLOC not read yet */

static void out_of_memory(void)
{
    perror("minipy");
    exit(2);
}

/* ------------------------------------------------- address_in_range() */

/* Which addresses are in an arena: a bit for each ARENA_SIZE-aligned
   address, in a tree of two levels indexed by the address's bits from
   ARENA_BITS up, as CPython keeps its arenas in a radix tree
   (arena_map_root). minipy's arenas are aligned to their size, so an
   address's arena is the address with its low ARENA_BITS cleared, and
   one bit per arena is enough; CPython's are not, and each of its leaves
   says where an arena starts and ends. Addresses are 48 bits. */
#define ADDRESS_BITS 48
#define KEY_BITS (ADDRESS_BITS - ARENA_BITS)            /* 28 */
#define L1_BITS (KEY_BITS / 2)
#define L2_BITS (KEY_BITS - L1_BITS)

typedef struct {
    uint64_t bits[((size_t)1 << L2_BITS) / 64];
} ArenaMapLeaf;

static ArenaMapLeaf *arena_map[(size_t)1 << L1_BITS];

static bool map_key(const void *p, size_t *i1, size_t *i2)
{
    uintptr_t a = (uintptr_t)p;
    if (a >> ADDRESS_BITS)
        return false;
    uintptr_t key = a >> ARENA_BITS;
    *i1 = key >> L2_BITS;
    *i2 = key & (((uintptr_t)1 << L2_BITS) - 1);
    return true;
}

static void arena_map_set(const void *base, bool on)
{
    size_t i1, i2;
    if (!map_key(base, &i1, &i2)) {
        fprintf(stderr, "minipy: an arena above 2**48\n");
        abort();
    }
    if (!arena_map[i1]) {
        arena_map[i1] = calloc(1, sizeof(ArenaMapLeaf));
        if (!arena_map[i1])
            out_of_memory();
    }
    uint64_t bit = (uint64_t)1 << (i2 % 64);
    if (on)
        arena_map[i1]->bits[i2 / 64] |= bit;
    else
        arena_map[i1]->bits[i2 / 64] &= ~bit;
}

bool address_in_range(const void *p)
{
    size_t i1, i2;
    if (!map_key(p, &i1, &i2) || !arena_map[i1])
        return false;
    return arena_map[i1]->bits[i2 / 64] >> (i2 % 64) & 1;
}

/* ------------------------------------------------------------- arenas */

/* mmap() gives page-aligned memory: ask for twice the size and give back
   the parts before and after an aligned arena. */
static ArenaObject *new_arena(void)
{
    uint8_t *m = mmap(NULL, 2 * ARENA_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (m == MAP_FAILED)
        out_of_memory();
    uintptr_t start = ((uintptr_t)m + ARENA_SIZE - 1) & ~(uintptr_t)(ARENA_SIZE - 1);
    uint8_t *base = (uint8_t *)start;
    if (base > m)
        munmap(m, (size_t)(base - m));
    if (base + ARENA_SIZE < m + 2 * ARENA_SIZE)
        munmap(base + ARENA_SIZE, (size_t)(m + 2 * ARENA_SIZE - (base + ARENA_SIZE)));
    ArenaObject *a = malloc(sizeof *a);
    if (!a)
        out_of_memory();
    *a = (ArenaObject){ .base = base, .nfreepools = MAX_POOLS_IN_ARENA, .next = arenas };
    if (arenas)
        arenas->prev = a;
    arenas = a;
    arena_map_set(base, true);
    POISON(base, ARENA_SIZE);
    alloc_stats.system_calls++;
    alloc_stats.system_bytes += ARENA_SIZE;
    alloc_stats.arenas++;
    int64_t live = alloc_stats.arenas - alloc_stats.arenas_freed;
    if (live > alloc_stats.max_arenas)
        alloc_stats.max_arenas = live;
    return a;
}

/* Every pool of the arena is free again: give its memory back, as
   CPython does with an arena whose pools are all free. */
static void free_arena(ArenaObject *a)
{
    if (a->prev)
        a->prev->next = a->next;
    else
        arenas = a->next;
    if (a->next)
        a->next->prev = a->prev;
    arena_map_set(a->base, false);
    UNPOISON(a->base, ARENA_SIZE);
    munmap(a->base, ARENA_SIZE);
    free(a);
    alloc_stats.arenas_freed++;
}

/* Is there a wholly free arena other than a? One is kept, as CPython
   keeps one (bpo-37257): otherwise a loop that takes a block from an
   empty arena and frees it would ask the system for an arena each time
   round. */
static bool another_free_arena(const ArenaObject *a)
{
    for (const ArenaObject *b = arenas; b; b = b->next)
        if (b != a && b->nfreepools == MAX_POOLS_IN_ARENA)
            return true;
    return false;
}

/* -------------------------------------------------------------- pools */

static void unlink_pool(Pool *pool)
{
    if (pool->prevpool)
        pool->prevpool->nextpool = pool->nextpool;
    else
        usedpools[pool->szidx] = pool->nextpool;
    if (pool->nextpool)
        pool->nextpool->prevpool = pool->prevpool;
    pool->nextpool = pool->prevpool = NULL;
}

static void link_pool(Pool *pool)
{
    pool->prevpool = NULL;
    pool->nextpool = usedpools[pool->szidx];
    if (pool->nextpool)
        pool->nextpool->prevpool = pool;
    usedpools[pool->szidx] = pool;
}

/* A pool for size class szidx: a free one from the arena that has the
   fewest free pools, so that the emptier arenas can empty out and be
   given back, as CPython keeps usable_arenas in that order; or a new
   arena. Its first block is handed out at once, so freeblock starts at
   the second, as in CPython's allocate_from_new_pool(). */
static Pool *new_pool(uint32_t szidx)
{
    ArenaObject *best = NULL;
    for (ArenaObject *a = arenas; a; a = a->next)
        if (a->nfreepools && (!best || a->nfreepools < best->nfreepools))
            best = a;
    if (!best)
        best = new_arena();
    Pool *pool;
    if (best->freepools) {
        pool = best->freepools;
        best->freepools = pool->nextpool;
    } else {
        pool = (Pool *)(best->base + best->ncut++ * POOL_SIZE);
        UNPOISON(pool, POOL_OVERHEAD);
    }
    best->nfreepools--;
    size_t size = INDEX2SIZE(szidx);
    *pool = (Pool){ .szidx = (uint16_t)szidx, .untouched_head = 1, .arena = best,
                    .nextoffset = (uint32_t)(POOL_OVERHEAD + 2 * size),
                    .maxnextoffset = (uint32_t)(POOL_SIZE - size) };
    pool->freeblock = (uint8_t *)pool + POOL_OVERHEAD + size;
    UNPOISON(pool->freeblock, sizeof(uint8_t *));
    *(uint8_t **)pool->freeblock = NULL;
    POISON(pool->freeblock, sizeof(uint8_t *));
    alloc_stats.pools++;
    link_pool(pool);
    return pool;
}

static int block_index(const Pool *pool, const uint8_t *block)
{
    return (int)((size_t)(block - (const uint8_t *)pool - POOL_OVERHEAD) / INDEX2SIZE(pool->szidx));
}

static void step(bool freed, bool fresh, bool new_pool, const Pool *pool, const uint8_t *block)
{
    if (alloc_hook)
        alloc_hook(&(AllocStep){ .freed = freed, .fresh = fresh, .new_pool = new_pool,
                                 .pool = pool, .index = block_index(pool, block) });
}

/* ------------------------------------------------- malloc and free */

static bool use_malloc(void)
{
    if (mode < 0) {
        const char *e = getenv("MINIPY_MALLOC");
        mode = e && strcmp(e, "malloc") == 0;
        alloc_stats.use_malloc = mode;
    }
    return mode;
}

static void *large(size_t size)
{
    void *p = malloc(size ? size : 1);
    if (!p)
        out_of_memory();
    alloc_stats.large++;
    alloc_stats.system_calls++;
    alloc_stats.system_bytes += (int64_t)size;
    return p;
}

/* CPython's pymalloc_alloc(): the first free block of the first pool of
   the size class with one; when that empties the pool's free list, the
   next untouched block becomes its free list (pymalloc_pool_extend());
   when there is none, the pool is full and leaves its size class's list. */
void *object_malloc(size_t size)
{
    if (use_malloc() || size == 0 || size > SMALL_REQUEST_THRESHOLD)
        return large(size);
    uint32_t szidx = (uint32_t)((size - 1) >> ALIGNMENT_SHIFT);
    Pool *pool = usedpools[szidx];
    if (!pool) {
        pool = new_pool(szidx);
        uint8_t *block = (uint8_t *)pool + POOL_OVERHEAD;
        UNPOISON(block, INDEX2SIZE(szidx));
        pool->count = 1;
        alloc_stats.blocks++;
        step(false, true, true, pool, block);
        return block;
    }
    uint8_t *block = pool->freeblock;
    UNPOISON(block, INDEX2SIZE(szidx));
    bool fresh = pool->untouched_head;
    pool->count++;
    pool->freeblock = *(uint8_t **)block;
    pool->untouched_head = 0;
    if (!pool->freeblock) {
        if (pool->nextoffset <= pool->maxnextoffset) {
            pool->untouched_head = 1;
            pool->freeblock = (uint8_t *)pool + pool->nextoffset;
            pool->nextoffset += (uint32_t)INDEX2SIZE(szidx);
            UNPOISON(pool->freeblock, sizeof(uint8_t *));
            *(uint8_t **)pool->freeblock = NULL;
            POISON(pool->freeblock, sizeof(uint8_t *));
        } else {
            unlink_pool(pool);  /* full */
        }
    }
    alloc_stats.blocks++;
    step(false, fresh, false, pool, block);
    return block;
}

/* CPython's pymalloc_free(): the block goes on the front of its pool's
   free list. A pool that was full has a free block again and goes back
   on its size class's list; a pool with no block in use goes back to its
   arena, and an arena with no pool in use is given back. */
void object_free(void *p)
{
    if (!p)
        return;
    alloc_stats.frees++;
    if (use_malloc() || !address_in_range(p)) {
        free(p);
        return;
    }
    Pool *pool = (Pool *)((uintptr_t)p & ~(uintptr_t)(POOL_SIZE - 1));
    uint8_t *block = p;
    bool was_full = pool->freeblock == NULL;
    *(uint8_t **)block = pool->freeblock;
    pool->freeblock = block;
    pool->untouched_head = 0;
    pool->count--;
    step(true, false, false, pool, block);
    POISON(block, INDEX2SIZE(pool->szidx));
    if (was_full)
        link_pool(pool);
    if (pool->count == 0) {
        ArenaObject *a = pool->arena;
        unlink_pool(pool);
        pool->nextpool = a->freepools;
        a->freepools = pool;
        if (++a->nfreepools == MAX_POOLS_IN_ARENA && another_free_arena(a))
            free_arena(a);
    }
}

/* ------------------------------------------------------ for the trace */

int pool_free_list(const Pool *pool, int *index, int max)
{
    int n = 0;
    size_t size = INDEX2SIZE(pool->szidx);
    for (uint8_t *b = pool->freeblock; b && n < max;) {
        index[n++] = block_index(pool, b);
        UNPOISON(b, sizeof(uint8_t *));
        uint8_t *next = *(uint8_t **)b;
        POISON(b, size);
        b = next;
    }
    return n;
}

int pools_in_use(const Pool **pools, int max)
{
    int n = 0;
    for (ArenaObject *a = arenas; a; a = a->next)
        for (uint32_t i = 0; i < a->ncut && n < max; i++) {
            const Pool *pool = (const Pool *)(a->base + i * POOL_SIZE);
            if (pool->count)
                pools[n++] = pool;
        }
    return n;
}

void alloc_stats_report(FILE *out)
{
    if (alloc_stats.use_malloc) {
        fprintf(out, "[alloc] MINIPY_MALLOC=malloc: %lld malloc() calls, for %lld bytes; "
                "%lld free() calls\n", (long long)alloc_stats.large,
                (long long)alloc_stats.system_bytes, (long long)alloc_stats.frees);
        return;
    }
    fprintf(out, "[alloc] %lld blocks handed out, %lld given back; %lld pools taken; "
            "%lld requests sent to malloc()\n", (long long)alloc_stats.blocks,
            (long long)alloc_stats.frees, (long long)alloc_stats.pools,
            (long long)alloc_stats.large);
    fprintf(out, "[alloc] arenas: %lld allocated, %lld freed, at most %lld at once\n",
            (long long)alloc_stats.arenas, (long long)alloc_stats.arenas_freed,
            (long long)alloc_stats.max_arenas);
    fprintf(out, "[alloc] calls to the system: %lld, for %lld bytes\n",
            (long long)alloc_stats.system_calls, (long long)alloc_stats.system_bytes);
}

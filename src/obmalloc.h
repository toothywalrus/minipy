/* The object allocator: the memory for minipy's objects comes from here,
 * as CPython's objects come from its pymalloc (Objects/obmalloc.c).
 *
 * A request of up to 512 bytes is rounded up to a multiple of 16, its
 * size class, and served from a pool: 16 KiB cut into blocks of that one
 * size, which keeps a list of its freed blocks. Pools are cut from
 * arenas of 1 MiB, which minipy asks the system for with mmap(). A larger
 * request goes to malloc(). These are CPython 3.15's sizes on a 64-bit
 * machine (Include/internal/pycore_obmalloc.h).
 *
 * MINIPY_MALLOC=malloc in the environment sends every request to malloc()
 * and free() instead, as PYTHONMALLOC=malloc does for CPython: what
 * AddressSanitizer needs to see each object as an allocation of its own.
 */
#ifndef MINIPY_OBMALLOC_H
#define MINIPY_OBMALLOC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define ALIGNMENT 16                    /* bytes; the size classes are 16 apart */
#define ALIGNMENT_SHIFT 4
#define SMALL_REQUEST_THRESHOLD 512     /* larger requests go to malloc() */
#define NB_SMALL_SIZE_CLASSES (SMALL_REQUEST_THRESHOLD / ALIGNMENT)
#define POOL_BITS 14
#define POOL_SIZE ((size_t)1 << POOL_BITS)     /* 16 KiB */
#define ARENA_BITS 20
#define ARENA_SIZE ((size_t)1 << ARENA_BITS)   /* 1 MiB */
#define MAX_POOLS_IN_ARENA (ARENA_SIZE / POOL_SIZE)

/* The bytes in size class i: 16, 32, ... 512. */
#define INDEX2SIZE(i) (((size_t)(i) + 1) << ALIGNMENT_SHIFT)

typedef struct ArenaObject ArenaObject;

/* The header at the start of each pool, as CPython's pool_header. */
typedef struct Pool {
    uint32_t count;             /* blocks handed out and not freed */
    uint16_t szidx;             /* the size class of its blocks */
    uint16_t untouched_head;    /* the free list's head was never handed out */
    uint8_t *freeblock;         /* the next block to hand out; NULL: full */
    struct Pool *nextpool;      /* the list of pools of its size class that */
    struct Pool *prevpool;      /*   have a free block, or the arena's free pools */
    ArenaObject *arena;
    uint32_t nextoffset;        /* the first block not cut yet */
    uint32_t maxnextoffset;     /* the last offset a whole block fits at */
} Pool;

/* The pool header rounded up to ALIGNMENT, where the first block starts. */
#define POOL_OVERHEAD ((sizeof(Pool) + ALIGNMENT - 1) & ~(size_t)(ALIGNMENT - 1))

void *object_malloc(size_t size);
void object_free(void *p);

/* Does p point into one of the arenas? CPython's address_in_range(). */
bool address_in_range(const void *p);

/* What the allocator did, for --alloc-stats: counted in both modes. */
typedef struct {
    bool use_malloc;            /* MINIPY_MALLOC=malloc */
    int64_t blocks;             /* requests served from pools */
    int64_t large;              /* requests sent to malloc() */
    int64_t frees;              /* blocks given back, and free() calls */
    int64_t system_calls;       /* mmap() and malloc() calls */
    int64_t system_bytes;       /* bytes asked of them */
    int64_t arenas, arenas_freed, max_arenas;
    int64_t pools;              /* pools taken from arenas, again after freed */
} AllocStats;

extern AllocStats alloc_stats;
void alloc_stats_report(FILE *out);

/* For the --trace-pool figure: the block numbers on a pool's free list,
   in order, at most max of them. */
int pool_free_list(const Pool *pool, int *index, int max);
/* The pools in use, in the order their size classes were first asked
   for: *n of them, at most max. */
int pools_in_use(const Pool **pools, int max);

/* Called after each block is handed out or freed, for the trace; NULL
   when nothing is tracing. fresh: it came from the pool's untouched
   blocks, not its free list. */
typedef struct {
    bool freed, fresh, new_pool;
    const Pool *pool;
    int index;
} AllocStep;

extern void (*alloc_hook)(const AllocStep *step);

#endif

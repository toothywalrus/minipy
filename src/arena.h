/* An arena: many small allocations, freed all at once.
 *
 * The parser allocates every AST node, list and string here, and nothing is
 * freed until the whole tree is no longer needed. CPython does the same with
 * PyArena (Python/pyarena.c).
 */
#ifndef MINIPY_ARENA_H
#define MINIPY_ARENA_H

#include <stddef.h>

typedef struct ArenaBlock ArenaBlock;

typedef struct {
    ArenaBlock *head;       /* the block being filled; older ones follow */
} Arena;

void arena_init(Arena *a);
void *arena_alloc(Arena *a, size_t size);       /* zeroed; exits if out of memory */
char *arena_strndup(Arena *a, const char *s, size_t len);
void arena_free(Arena *a);

#endif

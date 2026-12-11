/* The object allocator on its own (src/obmalloc.c): make check builds this
 * with and without AddressSanitizer and runs both. Each check prints a line
 * only when it fails; the last line is the count.
 */
#include <stdio.h>
#include <stdlib.h>

#include "obmalloc.h"

#if defined(__has_feature)
#  if __has_feature(address_sanitizer)
#    define ASAN 1
#  endif
#endif
#ifdef ASAN
#  include <sanitizer/asan_interface.h>
#endif

static int pass, fail;

#define CHECK(cond) \
    do { if (cond) pass++; else { fail++; printf("FAIL line %d: %s\n", __LINE__, #cond); } } while (0)

int main(void)
{
    /* A freed block is the next one handed out in its size class. */
    char *p = object_malloc(24), *q = object_malloc(24);
    CHECK(q == p + 32);                         /* 24 bytes: the 32-byte class */
    object_free(p);
#ifdef ASAN
    CHECK(__asan_address_is_poisoned(p));       /* freed: poisoned */
    CHECK(!__asan_address_is_poisoned(q));
#endif
    char *r = object_malloc(30);
    CHECK(r == p);
#ifdef ASAN
    CHECK(!__asan_address_is_poisoned(r + 29));
#endif

    /* 1 and 16 bytes share a class, in a pool of their own; 17 bytes is
       in the next class, 24's. */
    char *a = object_malloc(1), *b = object_malloc(16), *c = object_malloc(17);
    CHECK(b == a + 16);
    CHECK(((uintptr_t)a & ~(POOL_SIZE - 1)) != ((uintptr_t)p & ~(POOL_SIZE - 1)));
    CHECK(((uintptr_t)c & ~(POOL_SIZE - 1)) == ((uintptr_t)p & ~(POOL_SIZE - 1)));

    /* Over 512 bytes, and 0, go to malloc(). */
    int64_t large = alloc_stats.large;
    char *big = object_malloc(513), *none = object_malloc(0);
    CHECK(!address_in_range(big) && !address_in_range(none));
    CHECK(alloc_stats.large == large + 2);
    object_free(big);
    object_free(none);
    char local = 0;
    CHECK(!address_in_range(&local));

    /* Enough 512-byte blocks for several arenas: 31 to a pool, 64 pools to
       an arena. Freed, every arena but one is given back, and the first,
       which still holds the blocks above. */
    enum { N = 10000 };
    static void *many[N];
    int64_t arenas = alloc_stats.arenas;
    for (int i = 0; i < N; i++)
        many[i] = object_malloc(512);
    CHECK(alloc_stats.arenas - arenas >= 4);
    for (int i = 0; i < N; i++)
        object_free(many[i]);
    CHECK(alloc_stats.arenas - alloc_stats.arenas_freed == 2);

    object_free(q);
    object_free(r);
    object_free(a);
    object_free(b);
    object_free(c);
    CHECK(alloc_stats.blocks == alloc_stats.frees - 2);    /* the two malloc()s */
    printf("%d passed, %d failed\n", pass, fail);
    return fail != 0;
}

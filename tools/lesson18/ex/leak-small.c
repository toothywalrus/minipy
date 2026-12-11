/* tests/refbugs/leak.c as it was until lesson 17, built by the lesson 18
 * recorder against lesson 18's objects, where its ints are small ints.
 *
 * A planted bug: a missing decref().
 *
 * squares() builds the list [0, 1, 4] the way minipy's C code builds
 * objects. list_append() takes a reference of its own to the item, as
 * CPython's PyList_Append() does, so the caller must give back the one
 * int_new() returned. squares() forgets to, so each int it made keeps a
 * count one too high, and freeing the list does not free them.
 *
 * make refbugs builds it twice: leak-debug with REF_DEBUG, whose report
 * lists what is left alive, and leak-asan with AddressSanitizer, which
 * on macOS does not look for leaks (tests/refbugs.sh).
 */
#include "object.h"

static Object *squares(int n)          /* a new reference */
{
    Object *list = list_from(NULL, 0);
    for (int i = 0; i < n; i++) {
        Object *sq = int_new((int64_t)i * i);
        Object *r = list_append(list, sq);      /* a new reference to None */
        decref(r);
        /* missing: decref(sq); */
    }
    return list;
}

int main(void)
{
    objects_init();
    Object *list = squares(3);
    char buf[40];
    object_repr(list, buf, sizeof buf);
    printf("%s\n", buf);
    decref(list);
    refs_report(stdout);
    return 0;
}

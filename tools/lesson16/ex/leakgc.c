/* A missing decref() in a cycle: does the collector hide it? Two lists
 * refer to each other; a takes one reference too many, which nobody
 * gives back. Built like tests/refbugs/leak.c, with REF_DEBUG.
 */
#include <stdio.h>

#include "gc.h"
#include "object.h"

int main(void)
{
    objects_init();
    Object *a = list_from(NULL, 0), *b = list_from(NULL, 0);
    decref(list_append(a, b));          /* list_append() returns None */
    decref(list_append(b, a));
    incref(a);                          /* the planted bug */
    decref(a);
    decref(b);
    printf("gc_collect() found %lld\n", (long long)gc_collect());
    refs_report(stdout);
    return 0;
}

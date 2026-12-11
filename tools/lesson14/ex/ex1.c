/* first_or_none() promises a new reference, and returns None without
   one when the list is empty. */
#include "object.h"

static Object *first_or_none(Object *list)     /* a new reference */
{
    ListObject *l = (ListObject *)list;
    if (l->size == 0)
        return None;                            /* missing: incref(None) */
    return incref(l->items[0]);
}

int main(void)
{
    objects_init();
    Object *empty = list_from(NULL, 0);
    for (int i = 0; i < 3; i++) {
        Object *r = first_or_none(empty);
        printf("call %d\n", i + 1);
        fflush(stdout);
        decref(r);
    }
    decref(empty);
    refs_report(stdout);
    return 0;
}

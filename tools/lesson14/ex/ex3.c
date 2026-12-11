/* tests/refbugs/uaf.c with first_value() fixed: it increfs the value
 * before returning it, so its caller owns the reference it gives back. */
#include "object.h"

static Object *first_value(Object *d)  /* a new reference, or NULL */
{
    int64_t pos = 0;
    Object *key, *value;
    if (!dict_next(d, &pos, &key, &value))
        return NULL;
    return incref(value);
}

int main(void)
{
    objects_init();
    Object *d = dict_new();
    Object *k = str_from_utf8("price", 5), *v = int_new(300);
    dict_setitem(d, k, v);              /* the dict takes references of its own */
    decref(k);
    decref(v);
    Object *first = first_value(d);
    char buf[40];
    object_repr(first, buf, sizeof buf);
    printf("first value: %s\n", buf);
    decref(first);                      /* the caller's own reference */
    decref(d);                          /* frees the dict, and the int with it */
    refs_report(stdout);
    return 0;
}

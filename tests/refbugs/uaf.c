/* A planted bug: a missing incref().
 *
 * first_value() returns the first value of a dict, read with dict_next(),
 * which lends it: the reference stays the dict's, as with CPython's
 * PyDict_Next(). The function's comment promises a new reference, so it
 * should incref() the value before returning it, and it does not. Its
 * caller gives back what it was told it owns, the count drops to 0 while
 * the dict still holds the value, and the dict's own decref() later reads
 * the freed int.
 *
 * make refbugs builds it with AddressSanitizer as uaf-asan, which must
 * stop it with a heap-use-after-free report (tests/refbugs.sh), and with
 * REF_DEBUG as uaf-debug, whose behaviour is undefined.
 *
 * The value is 3000: a small int (-5 to 1024) is immortal since lesson
 * 18, never freed, and the missing incref() would do no harm.
 */
#include "object.h"

static Object *first_value(Object *d)  /* a new reference, or NULL */
{
    int64_t pos = 0;
    Object *key, *value;
    if (!dict_next(d, &pos, &key, &value))
        return NULL;
    return value;                       /* missing: incref(value) */
}

int main(void)
{
    objects_init();
    Object *d = dict_new();
    Object *k = str_from_utf8("price", 5), *v = int_new(3000);
    dict_setitem(d, k, v);              /* the dict takes references of its own */
    decref(k);
    decref(v);
    Object *first = first_value(d);
    char buf[40];
    object_repr(first, buf, sizeof buf);
    printf("first value: %s\n", buf);
    decref(first);                      /* the int's last reference: freed */
    decref(d);                          /* gives back the dict's, to the freed int */
    refs_report(stdout);
    return 0;
}

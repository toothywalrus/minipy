/* Objects.
 *
 * Every value is an object, and every object starts with the same header:
 * a reference count and a pointer to its type. Code that holds an Object *
 * can always read those two fields, whatever the object is, as CPython's
 * code can with PyObject (Include/object.h). A type is an object too, with
 * the same header, so it has a type of its own: Type_Type, whose type is
 * itself.
 */
#ifndef MINIPY_OBJECT_H
#define MINIPY_OBJECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct TypeObject TypeObject;

/* The header. */
typedef struct {
    int64_t refcnt;             /* references to this object */
    TypeObject *type;
} Object;

/* What every type provides. The functions are its first slots; lesson 7
   adds the ones operators use. */
struct TypeObject {
    Object base;                /* a type is an object */
    const char *name;
    void (*dealloc)(Object *self);                  /* refcnt reached 0 */
    int (*repr)(Object *self, char *buf, size_t size);  /* like snprintf */
};

/* An int: the header, then the value. Still 64 bits until lesson 8. */
typedef struct {
    Object base;
    int64_t value;
} IntObject;

extern TypeObject Type_Type, Int_Type, Bool_Type, NoneType_Type;

/* The static objects: made by the C compiler, never freed. True and False
   are ints whose type is bool, as in CPython. */
extern Object None_Object;
extern IntObject True_Object, False_Object;
#define None (&None_Object)
#define True ((Object *)&True_Object)
#define False ((Object *)&False_Object)

Object *int_new(int64_t value);         /* a new reference */
Object *bool_from(bool b);              /* a new reference to True or False */

static inline Object *incref(Object *o)
{
    o->refcnt++;
    return o;
}

void object_dealloc(Object *o);

static inline void decref(Object *o)
{
    if (--o->refcnt == 0)
        object_dealloc(o);
}

/* Python's repr() of the object into buf; returns what snprintf returns. */
int object_repr(Object *o, char *buf, size_t size);

/* An int or a bool: both keep their value in an IntObject. */
static inline bool is_int(const Object *o)
{
    return o->type == &Int_Type || o->type == &Bool_Type;
}

static inline int64_t int_value(const Object *o)
{
    return ((const IntObject *)o)->value;
}

/* Counting, for --refs: heap objects made and freed so far. */
extern int64_t objects_created, objects_freed;

/* Static objects whose count is not what it was at the start, written as
   "None 3, int 2" into buf; returns how many there are. */
int static_objects_changed(char *buf, size_t size);

/* The name of a function in a type's slots, like "int_dealloc", for the
   traces; NULL if it is not one of minipy's. */
const char *slot_function_name(void (*fn)(void));

/* Called after a heap object is made and before one is freed, for the
   heap trace. NULL when nothing is tracing. */
extern void (*object_hook)(Object *o, bool made);

#endif

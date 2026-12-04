/* Objects: see object.h. */
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "object.h"

int64_t objects_created, objects_freed;
void (*object_hook)(Object *o, bool made);

/* A static object's count should never reach 0: the interpreter holds one
   reference to each of them from start to end. If it does, a decref was
   one too many, and freeing memory the C compiler laid out would be worse
   than stopping. */
static void static_dealloc(Object *self)
{
    char buf[64];
    object_repr(self, buf, sizeof buf);
    fprintf(stderr, "minipy: fatal: the reference count of %s reached 0\n", buf);
    abort();
}

static int type_repr(Object *self, char *buf, size_t size)
{
    return snprintf(buf, size, "<class '%s'>", ((TypeObject *)self)->name);
}

static int int_repr(Object *self, char *buf, size_t size)
{
    return snprintf(buf, size, "%" PRId64, int_value(self));
}

static int bool_repr(Object *self, char *buf, size_t size)
{
    return snprintf(buf, size, "%s", self == True ? "True" : "False");
}

static int none_repr(Object *self, char *buf, size_t size)
{
    (void)self;
    return snprintf(buf, size, "None");
}

static void int_dealloc(Object *self)
{
    if (object_hook)
        object_hook(self, false);
    objects_freed++;
    free(self);
}

/* The type of every type, its own included. */
TypeObject Type_Type = { { 1, &Type_Type }, "type", static_dealloc, type_repr };

TypeObject Int_Type = { { 1, &Type_Type }, "int", int_dealloc, int_repr };
TypeObject Bool_Type = { { 1, &Type_Type }, "bool", static_dealloc, bool_repr };
TypeObject NoneType_Type = { { 1, &Type_Type }, "NoneType", static_dealloc, none_repr };

Object None_Object = { 1, &NoneType_Type };
IntObject True_Object = { { 1, &Bool_Type }, 1 };
IntObject False_Object = { { 1, &Bool_Type }, 0 };

Object *int_new(int64_t value)
{
    IntObject *o = malloc(sizeof *o);
    if (!o) {
        perror("minipy");
        exit(2);
    }
    o->base.refcnt = 1;
    o->base.type = &Int_Type;
    o->value = value;
    objects_created++;
    if (object_hook)
        object_hook(&o->base, true);
    return &o->base;
}

Object *bool_from(bool b)
{
    return incref(b ? True : False);
}

/* The count reached 0: the type knows how to free its objects. */
void object_dealloc(Object *o)
{
    o->type->dealloc(o);
}

int object_repr(Object *o, char *buf, size_t size)
{
    return o->type->repr(o, buf, size);
}

int static_objects_changed(char *buf, size_t size)
{
    Object *statics[] = { &Type_Type.base, &Int_Type.base, &Bool_Type.base,
                          &NoneType_Type.base, None, True, False };
    const char *names[] = { "type", "int", "bool", "NoneType", "None", "True", "False" };
    int n = 0;
    size_t used = 0;
    buf[0] = '\0';
    for (size_t i = 0; i < sizeof statics / sizeof statics[0]; i++) {
        if (statics[i]->refcnt == 1)
            continue;
        if (used < size)
            used += (size_t)snprintf(buf + used, size - used, "%s%s %" PRId64, n ? ", " : "",
                                     names[i], statics[i]->refcnt);
        n++;
    }
    return n;
}

#define SLOT(f) { (void (*)(void))f, #f }
static const struct { void (*fn)(void); const char *name; } slot_functions[] = {
    SLOT(static_dealloc), SLOT(int_dealloc),
    SLOT(type_repr), SLOT(int_repr), SLOT(bool_repr), SLOT(none_repr),
};

const char *slot_function_name(void (*fn)(void))
{
    for (size_t i = 0; i < sizeof slot_functions / sizeof slot_functions[0]; i++)
        if (slot_functions[i].fn == fn)
            return slot_functions[i].name;
    return NULL;
}

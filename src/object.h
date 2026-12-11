/* Objects.
 *
 * Every value is an object, and every object starts with the same header:
 * a reference count and a pointer to its type. Code that holds an Object *
 * can always read those two fields, whatever the object is, as CPython's
 * code can with PyObject (Include/object.h). A type is an object too, with
 * the same header, so it has a type of its own: Type_Type, whose type is
 * itself.
 *
 * What an object can do is on its type, in slots: pointers to the
 * functions that free it, print it, add it, compare it. The evaluator
 * never looks at what kind of object it has; it calls binary_op(),
 * rich_compare() or is_true(), which find the function in the operands'
 * types, as CPython's PyNumber_Add() and PyObject_RichCompare() do.
 */
#ifndef MINIPY_OBJECT_H
#define MINIPY_OBJECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "obmalloc.h"

typedef struct TypeObject TypeObject;

/* The header. The debug build (make minipy-debug, which defines REF_DEBUG)
   adds three fields to every object, for --refs: the links of a list of
   the heap objects alive, and the object's number in the order the
   program made them, the "#3" of "list #3". */
typedef struct Object {
    int64_t refcnt;             /* references to this object */
    TypeObject *type;
#ifdef REF_DEBUG
    struct Object *live_prev, *live_next;
    int64_t serial;             /* 0: one of the interpreter's own */
#endif
} Object;

/* An immortal object: one whose count incref() and decref() leave alone,
   so that it is never freed by its count, as CPython's immortal objects
   (PEP 683, Include/refcount.h). The mark is the count itself: any count
   at or above IMMORTAL_REFCNT, 3 << 30, the value CPython's 64-bit build
   gives an immortal object, so sys.getrefcount() shows the same number in
   both. CPython tests the low 32 bits only, and gives incref and decref
   different thresholds, for C extensions built before 3.12 that change
   the count without the test; minipy has none. */
#define IMMORTAL_REFCNT ((int64_t)3 << 30)

static inline bool is_immortal(const Object *o)
{
    return o->refcnt >= IMMORTAL_REFCNT;
}

/* The header of a static object, which the C compiler lays out: immortal,
   as CPython's PyObject_HEAD_INIT makes every static object since 3.12. */
#define STATIC_HEADER(t) { .refcnt = IMMORTAL_REFCNT, .type = (t) }

/* A slot returns a new reference, or NULL with an error set (err_format),
   or, for the operators, a new reference to NotImplemented: "not for these
   operands", which lets the other operand's type try. */
typedef Object *(*BinaryFunc)(Object *a, Object *b);
typedef Object *(*UnaryFunc)(Object *a);
typedef int (*InquiryFunc)(Object *a);          /* 1, 0, or -1 on error */
typedef int64_t (*LenFunc)(Object *a);          /* -1 on error */
typedef int64_t (*HashFunc)(Object *a);         /* -1 on error */
typedef Object *(*SizeArgFunc)(Object *a, int64_t n);
typedef int (*ObjObjArgFunc)(Object *a, Object *key, Object *value);  /* 0, or -1 */
typedef int (*ObjObjFunc)(Object *a, Object *b);   /* 1, 0, or -1 on error */
typedef char *(*ReprAllocFunc)(Object *a);      /* malloc()ed, or NULL on error */
typedef int (*VisitFunc)(Object *o, void *arg);
typedef int (*TraverseFunc)(Object *self, VisitFunc visit, void *arg);

/* The comparisons, in CPython's order (Py_LT to Py_GE). */
typedef enum { CMP_LT, CMP_LE, CMP_EQ, CMP_NE, CMP_GT, CMP_GE } CmpOp;
typedef Object *(*RichCmpFunc)(Object *a, Object *b, CmpOp op);

/* The number slots, as in CPython's PyNumberMethods, minus the ones
   minipy has no use for yet: divmod, abs, int, float, index, matrix
   multiplication and the in-place versions. */
typedef struct {
    BinaryFunc nb_add;
    BinaryFunc nb_subtract;
    BinaryFunc nb_multiply;
    BinaryFunc nb_remainder;
    BinaryFunc nb_power;
    UnaryFunc nb_negative;
    UnaryFunc nb_positive;
    InquiryFunc nb_bool;
    UnaryFunc nb_invert;
    BinaryFunc nb_lshift;
    BinaryFunc nb_rshift;
    BinaryFunc nb_and;
    BinaryFunc nb_xor;
    BinaryFunc nb_or;
    BinaryFunc nb_floor_divide;
    BinaryFunc nb_true_divide;
} NumberMethods;

/* The sequence slots, as in CPython's PySequenceMethods, minus the ones
   minipy has no use for yet. binary_op() falls back on sq_concat for +
   and on sq_repeat for *, as PyNumber_Add() and PyNumber_Multiply() do. */
typedef struct {
    LenFunc sq_length;
    BinaryFunc sq_concat;
    SizeArgFunc sq_repeat;
    BinaryFunc sq_inplace_concat;   /* a += b; NULL: sq_concat */
    SizeArgFunc sq_inplace_repeat;  /* a *= n; NULL: sq_repeat */
    ObjObjFunc sq_contains;     /* item in a: sq_contains(a, item) */
} SequenceMethods;

/* What every type provides. A NULL slot is filled from base_type by
   type_ready(), so a subclass has its base's behaviour unless it says
   otherwise. */
struct TypeObject {
    Object base;                /* a type is an object */
    const char *name;
    TypeObject *base_type;      /* CPython's tp_base; NULL: no base */
    void (*dealloc)(Object *self);                  /* refcnt reached 0 */
    int (*repr)(Object *self, char *buf, size_t size);  /* like snprintf;
                                   -1 with an error set and buf "" if it fails */
    ReprAllocFunc repr_alloc;   /* instead of repr, for a type whose repr is
                                   made of other objects' reprs */
    NumberMethods *as_number;   /* NULL: no number slots at all */
    SequenceMethods *as_sequence;   /* NULL: not a sequence */
    LenFunc length;             /* len(o) of a mapping: CPython's mp_length */
    BinaryFunc subscript;       /* o[key]: CPython's mp_subscript */
    ObjObjArgFunc ass_subscript;    /* o[key] = value: mp_ass_subscript; with
                                   value NULL, del o[key] */
    RichCmpFunc richcompare;
    HashFunc hash;              /* NULL: unhashable */
    UnaryFunc str;              /* str(o); NULL: the repr */
    TraverseFunc traverse;      /* calls visit on each object it refers to;
                                   NULL: it refers to none, and has no GCHead
                                   (gc.h) */
    InquiryFunc clear;          /* drops those references; NULL: cannot */
    bool ready;
};

/* An int of any size: the header, then its absolute value as an array of
   30-bit digits, least significant first, in base 2**30, as in CPython's
   default build. Each digit is kept in 32 bits, so that two of them
   multiplied, plus a carry, fit in 64 (twodigits). size counts the digits
   in use and carries the sign: -2 is a negative int of two digits, and 0
   is zero, with no digit in use. CPython kept the sign in its size the
   same way until 3.11; 3.12 moved it to the low bits of lv_tag.

   The array is declared with one digit, as CPython declares ob_digit, and
   int_alloc() allocates as many as the value needs. The top digit in use
   is never 0: int_normalize() drops leading zero digits. */
typedef uint32_t digit;
typedef uint64_t twodigits;
#define INT_SHIFT 30
#define INT_BASE ((digit)1 << INT_SHIFT)
#define INT_MASK ((digit)(INT_BASE - 1))

typedef struct {
    Object base;
    int64_t size;
    digit digits[1];
} IntObject;

/* A float: the header, then a C double, as CPython's PyFloatObject. */
typedef struct {
    Object base;
    double value;
} FloatObject;

/* A str: the header, the length in code points, the hash once computed,
   and how many bytes each code point takes, then the code points
   themselves in one block with the header, as in CPython's compact
   strings (PEP 393): one byte each if every code point is below 256, two
   if every one is below 65536, four otherwise; and a 0 after the last.
   ascii says every code point is below 128, and interned whether the str
   is in the table of interned strs (str_intern()), and how. */
typedef struct {
    Object base;
    int64_t length;
    int64_t hash;               /* -1 until hash() computes it */
    uint8_t kind;               /* 1, 2 or 4 */
    bool ascii;
    uint8_t interned;           /* STR_NOT_INTERNED, ...: CPython's SSTATE_* */
} StrObject;

enum { STR_NOT_INTERNED, STR_INTERNED_MORTAL, STR_INTERNED_IMMORTAL };

/* The code points of a str, right after its header. */
static inline void *str_data(const Object *o)
{
    return (void *)((StrObject *)o + 1);
}

/* A list: the header, how many items it holds and how many it has room
   for, and a pointer to a separate array of that many item pointers, as
   CPython's PyListObject. Appending grows the array by more than one, so
   most appends need no realloc(): list_resize() in listobject.c. */
typedef struct {
    Object base;
    int64_t size;
    int64_t allocated;
    Object **items;             /* NULL if allocated is 0 */
} ListObject;

/* A tuple: the header, its size, its hash once computed, and the item
   pointers in the same block, exactly as many as it holds, as CPython's
   PyTupleObject. */
typedef struct {
    Object base;
    int64_t size;
    int64_t hash;               /* -1 until hash() computes it */
    Object *items[];
} TupleObject;

/* A dict, as CPython's PyDictObject with a combined table: the header, the
   number of items, and a pointer to a separate block, the keys object,
   which holds the hash table and the entries. keys is NULL until the
   first item is added, as CPython's empty dicts share Py_EMPTY_KEYS.

   The keys object is two arrays after a small header. indices is the hash
   table: 1 << log2_size slots, each holding the number of an entry, or
   DKIX_EMPTY (never used) or DKIX_DUMMY (its entry was deleted); a slot
   takes 1, 2, 4 or 8 bytes, the fewest that can number every entry.
   After it come the entries, in the order the keys were added: two
   thirds as many as there are slots, so the table is never more than
   two thirds full. A deleted entry keeps its place, with key and value
   NULL, until the next resize; that is how a dict keeps its order. */
typedef struct {
    int64_t hash;               /* the key's hash, kept so a resize need not
                                   ask the key again */
    Object *key;                /* NULL: deleted */
    Object *value;
} DictEntry;

typedef struct {
    uint8_t log2_size;          /* the table has 1 << log2_size slots */
    uint8_t log2_index_bytes;   /* and takes 1 << log2_index_bytes bytes */
    int64_t usable;             /* entries that can still be appended */
    int64_t nentries;           /* entries used so far, deleted ones too */
    char indices[];             /* the table; then the entries */
} DictKeys;

#define DKIX_EMPTY (-1)
#define DKIX_DUMMY (-2)
#define DKIX_ERROR (-3)

typedef struct {
    Object base;
    int64_t used;               /* items in the dict */
    DictKeys *keys;             /* NULL: no item was ever added */
} DictObject;

static inline DictEntry *dict_entries(DictKeys *k)
{
    return (DictEntry *)(k->indices + ((size_t)1 << k->log2_index_bytes));
}

/* Slot i of the table: an entry's number, DKIX_EMPTY or DKIX_DUMMY. */
int64_t dict_slot(const DictKeys *k, size_t i);

extern TypeObject Type_Type, Int_Type, Bool_Type, Float_Type, Str_Type, List_Type, Tuple_Type,
    Dict_Type, NoneType_Type, NotImplementedType_Type;

/* The static objects: made by the C compiler, never freed. True and False
   are ints whose type is bool, as in CPython. */
extern Object None_Object, NotImplemented_Object;
extern IntObject True_Object, False_Object;
#define None (&None_Object)
#define NotImplemented (&NotImplemented_Object)
#define True ((Object *)&True_Object)
#define False ((Object *)&False_Object)

/* Fill the static types' empty slots from their bases; once, at start. */
void objects_init(void);

/* A new reference to an int with this value: one of the small ints, from
   -5 to 1024, which are immortal and made once, as CPython 3.15's; or a
   new object. */
Object *int_new(int64_t value);
#define NSMALLNEGINTS 5
#define NSMALLPOSINTS 1025
void int_small_init(void);              /* once, from objects_init() */
bool int_is_small(const Object *o);     /* one of the small ints? */
Object *float_new(double value);        /* a new reference */

/* The int whose decimal digits are s[0..len), or NULL with an error set:
   a ValueError past 4300 digits, CPython's default limit. */
Object *int_from_decimal(const char *s, int len);

/* A str from UTF-8 text: s[0..len). A new reference. */
Object *str_from_utf8(const char *s, int64_t len);

/* Interning: one str object for each text in the table, as CPython's
   interned strings. str_intern() takes the reference to s and returns a
   new reference to the str in the table with s's text: s itself, now in
   the table, or the one that was there first, and s is given back. With
   immortal set, that str is made immortal, as the names are (CPython's
   _PyUnicode_InternImmortal()); a mortal one leaves the table when its
   count frees it. str_intern_utf8() is str_intern(str_from_utf8()), but
   makes no str when the text is in the table already. */
Object *str_intern(Object *s, bool immortal);
Object *str_intern_utf8(const char *s, int64_t len, bool immortal);

/* Is this text one CPython interns when it is a constant: ASCII letters,
   digits and underscores only (should_intern_string())? */
bool str_is_identifier_like(const char *s, int64_t len);

/* Free the immortal strs in the table, at the very end, as CPython's
   _PyUnicode_ClearInterned() does when it shuts down. */
void str_interned_clear(void);

/* The str's text as UTF-8 in a new malloc()ed string of *len bytes. With
   strict set, it is encoded as CPython 3.15 writes to stdout, in UTF-8
   mode with the surrogateescape error handler: U+DC80 to U+DCFF become
   the bytes 0x80 to 0xFF, and any other surrogate is a UnicodeEncodeError
   (NULL). With strict unset, surrogates are encoded as other code points
   are, for repr(). */
char *str_as_utf8(const Object *o, int64_t *len, bool strict);

/* The code point at index i of a str. */
uint32_t str_read(const Object *o, int64_t i);

/* A new list or tuple of n items, which it takes the references to. */
Object *list_from(Object **items, int64_t n);
Object *tuple_from(Object **items, int64_t n);

/* xs.append(v) and xs.pop(i): a new reference to None or to the item, or
   NULL with an error set. has_index false is xs.pop(). */
Object *list_append(Object *list, Object *v);
Object *list_pop(Object *list, bool has_index, Object *index);

/* A new empty dict, as {} makes. */
Object *dict_new(void);

/* A dict display, {k0: v0, k1: v1}: kv holds k0, v0, k1, v1..., n pairs,
   whose references it takes. A table big enough for n items is allocated
   first, as CPython's _PyDict_FromItems() does. A new reference, or NULL
   with an error set (an unhashable key). */
Object *dict_from(Object **kv, int64_t n);

/* d[key] = value. The dict takes its own references to key and value; the
   caller keeps its own. 0, or -1 with an error set. */
int dict_setitem(Object *d, Object *key, Object *value);

/* d[key]: 1 and a new reference in *value, 0 if the key is not there, or
   -1 with an error set, as CPython's PyDict_GetItemRef(). */
int dict_getitem_ref(Object *d, Object *key, Object **value);

/* The next item of the dict in order, from *pos (start at 0): true, with
   borrowed references in *key and *value (either may be NULL), or false
   at the end, as CPython's PyDict_Next(). */
bool dict_next(const Object *d, int64_t *pos, Object **key, Object **value);

/* item in container, as CPython's PySequence_Contains(): 1, 0, or -1
   with an error set. */
int object_contains(Object *container, Object *item);

/* del o[key]: 0, or -1 with an error set. */
int object_delitem(Object *o, Object *key);

/* Compare two arrays of items as Python compares lists and tuples: item
   by item until two differ (an item is equal to itself), then by those
   two, or, if none differ, by length. A new reference to the result, or
   NULL with an error set. */
Object *items_compare(Object **a, int64_t na, Object **b, int64_t nb, CmpOp op);

/* item in a list or tuple of these n items: 1 if one of them is item or
   equal to it, comparing in order, 0 if none, -1 with an error set. */
int items_contain(Object **items, int64_t n, Object *item);

/* repr() of a list or tuple: open, the items' reprs joined by ", ",
   a comma after a single item if one_comma, then close; or open...close
   if self is already being shown further out. A malloc()ed string, or
   NULL with an error set. repr_enter() and repr_leave() keep the stack
   of objects being shown. */
char *items_repr(Object *self, Object **items, int64_t n, const char *open,
                 const char *close, bool one_comma);
bool repr_enter(const Object *o);
void repr_leave(void);

/* The items of a list, tuple or str, for list += and the like: a new
   malloc()ed array of new references, its length in *n, or NULL with a
   TypeError set if o is none of those (minipy has no iterators yet). */
Object **items_of(Object *o, int64_t *n);

/* Python's str(o), len(o), hash(o) and o[key]: a new reference, or NULL
   (-1 for len and hash) with an error set. */
Object *object_str(Object *o);
int64_t object_length(Object *o);
int64_t object_hash(Object *o);
Object *object_getitem(Object *o, Object *key);
int object_setitem(Object *o, Object *key, Object *value);     /* 0, or -1 */

/* The in-place operators, a += b and a *= b, as CPython's
   PyNumber_InPlaceAdd() and PyNumber_InPlaceMultiply(): the number slots,
   then the sequence's in-place slots. Other operators are binary_op(). */
Object *inplace_op(Object *v, Object *w, size_t slot, const char *op_name);

/* An int used as an index or a count: its value, or false with an error
   set if it does not fit in 64 bits, of type error ("IndexError" or
   "OverflowError"), as CPython's PyNumber_AsSsize_t(). key must be an
   int. */
bool index_value(Object *key, int64_t *out, const char *error);

/* The hash of a pointer, for objects hashed by identity, as CPython's
   Py_HashPointer(). */
int64_t hash_pointer(const void *p);

/* The int as a C double, rounded to nearest; false with an OverflowError
   set if it is too large. */
bool int_as_double(const Object *o, double *out);

/* Compare the int n with a finite double f exactly: -1, 0 or 1. */
int int_compare_double(const Object *n, double f);

/* The int's value if it fits in an int64_t; false if not. */
bool int_as_int64(const Object *o, int64_t *out);
Object *bool_from(bool b);              /* a new reference to True or False */

/* Reference counting.
 *
 * An object's refcnt is the number of references to it that someone owns:
 * a variable, a list's item, a dict's key or value, a C local that will
 * give it back. The object is freed when the last of them is given back.
 * Every Object * in minipy's C code is one of three kinds, and each
 * function's comment says which it takes and returns:
 *
 * - A new reference is owned by whoever receives it, who must give it
 *   back with decref() or pass it on. eval(), every slot, and the
 *   functions that return an object (int_new(), list_append(),
 *   dict_getitem_ref(), object_getitem()) return new references, as
 *   CPython's PyObject_GetItem() and PyDict_GetItemRef() do.
 * - A borrowed reference is used without owning it: it is good only as
 *   long as something else is known to hold the object. Arguments are
 *   borrowed (binary_op(a, b) does not give back a or b), and so are the
 *   key and value dict_next() returns, as CPython's PyDict_Next() lends
 *   them. To keep a borrowed object, incref() it.
 * - A reference taken over (CPython says "stolen") is a new reference the
 *   caller hands to a function, which owns it from then on: list_from(),
 *   tuple_from() and dict_from() take the references to their items, as
 *   CPython's PyList_SET_ITEM() and PyTuple_SET_ITEM() do.
 *
 * The static objects (None, True, False, NotImplemented, the types and
 * the small ints) are immortal: incref() and decref() leave their counts
 * alone. --refs still checks that each count is back where it started,
 * which since lesson 18 it always is. */

#ifdef REF_DEBUG
/* The debug build's count of every reference held, as CPython's debug
   build keeps one for sys.gettotalrefcount(): each new object adds 1, each
   incref() 1, each decref() takes 1 away. References to immortal objects
   are not counted, as in CPython: incref() and decref() return before
   they get to the total. */
extern int64_t ref_total;
#endif

static inline Object *incref(Object *o)
{
    if (is_immortal(o))
        return o;
#ifdef REF_DEBUG
    ref_total++;
#endif
    o->refcnt++;
    return o;
}

/* The count reached 0: free the object, now or, deep inside other frees,
   a little later (see object.c). */
void object_dealloc(Object *o);

/* The dealloc slot of the static objects' types: their counts never reach
   0, so if one does, it stops the program. */
void static_dealloc(Object *self);

static inline void decref(Object *o)
{
    if (is_immortal(o))
        return;
#ifdef REF_DEBUG
    ref_total--;
#endif
    if (--o->refcnt == 0)
        object_dealloc(o);
}

/* Python's repr() of the object into buf; returns what snprintf returns. */
int object_repr(Object *o, char *buf, size_t size);

/* Is t the type sub, or one of its bases? */
bool type_is_subtype(const TypeObject *sub, const TypeObject *t);

/* An int or a bool: both keep their value in an IntObject. */
static inline bool is_int(const Object *o)
{
    return type_is_subtype(o->type, &Int_Type);
}

static inline bool is_str(const Object *o)
{
    return o->type == &Str_Type;
}

static inline bool is_list(const Object *o)
{
    return o->type == &List_Type;
}

static inline bool is_tuple(const Object *o)
{
    return o->type == &Tuple_Type;
}

static inline bool is_float(const Object *o)
{
    return o->type == &Float_Type;
}

static inline double float_value(const Object *o)
{
    return ((const FloatObject *)o)->value;
}

/* Python's repr() of o in a new malloc()ed string, or NULL with an error
   set. */
char *object_repr_alloc(Object *o);

/* The operators. slot is offsetof(NumberMethods, nb_...), and op_name is
   what an error message calls the operator ("+", "+=", "-"). Each returns
   a new reference, or NULL with an error set. */
Object *binary_op(Object *v, Object *w, size_t slot, const char *op_name);
Object *unary_op(Object *v, size_t slot, const char *op_name);
Object *rich_compare(Object *v, Object *w, CmpOp op);
int is_true(Object *v);                 /* 1, 0, or -1 with an error set */

#define NB_SLOT(name) offsetof(NumberMethods, name)

/* The error being raised, like CPython's current exception: a slot that
   fails sets it with err_format() and returns NULL, and the evaluator
   takes it with err_take() to report it where the expression is. */
void err_format(const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;
const char *err_take(void);             /* the message; clears it */

/* Counting, for --refs: heap objects made and freed so far, and the frees
   object_dealloc() put off to keep the C stack shallow. objects_quiet is
   set while the interpreter makes its own objects (eval.c), which are not
   the program's: the debug build numbers them 0. */
extern int64_t objects_created, objects_freed, frees_deferred;
extern bool objects_quiet;

/* Every heap object passes through these two: object_made() when it has
   just been allocated, which sets its count to 1 and its type, and
   object_freed() just before its memory is given back. They count it for
   --refs, and in the debug build keep the list of live objects. */
void object_made(Object *o, TypeObject *type);
void object_freed(Object *o);

/* What --refs prints on out once the program is over: how many heap
   objects are left alive, made and freed, and the static objects whose
   counts are not back where they started. The debug build first prints
   the total of references held and each object left alive. */
void refs_report(FILE *out);

/* Static objects whose count is not what it was at the start, written as
   "None 3, int 2" into buf; returns how many there are. */
int static_objects_changed(char *buf, size_t size);

/* The name of a function in a type's slots, like "int_dealloc", for the
   traces; NULL if it is not one of minipy's. Each file of types lists its
   own, ending with { NULL, NULL }. */
const char *slot_function_name(void (*fn)(void));

typedef struct {
    void (*fn)(void);
    const char *name;
} SlotName;

extern const SlotName int_slot_names[];    /* intobject.c */
extern const SlotName float_slot_names[];  /* floatobject.c */
extern const SlotName str_slot_names[];    /* strobject.c */
extern const SlotName list_slot_names[];   /* listobject.c */
extern const SlotName tuple_slot_names[];  /* tupleobject.c */
extern const SlotName dict_slot_names[];   /* dictobject.c */

/* Called after a heap object is made and before one is freed, for the
   heap trace. NULL when nothing is tracing. */
extern void (*object_hook)(Object *o, bool made);

/* What binary_op() does, step by step, for the --trace-ops figure. NULL
   when nothing is tracing. */
typedef enum {
    OP_START,       /* v, w, slot, op_name */
    OP_SLOT_V,      /* v's type's slot: fn, or NULL */
    OP_SLOT_W,      /* w's type's slot: fn, or NULL if the same type,
                       none, or the same function as v's */
    OP_CALLED,      /* fn(v, w) returned result (NotImplemented, a value,
                       or NULL) */
    OP_SEQUENCE,    /* no number slot took + or *: the sequence slot seq_slot
                       of type, seq_fn, is called instead */
    OP_TYPE_ERROR   /* both declined */
} OpStepKind;

typedef struct {
    OpStepKind kind;
    Object *v, *w, *result;
    size_t slot;
    const char *op_name;
    BinaryFunc fn;
    const TypeObject *type;     /* whose slot fn is (OP_SLOT_*, OP_CALLED,
                                   OP_SEQUENCE) */
    bool inplace;               /* OP_START: inplace_op(), not binary_op() */
    const char *seq_slot;       /* OP_SEQUENCE: "sq_concat" and the like */
    void (*seq_fn)(void);       /* OP_SEQUENCE: the function in it */
} OpStep;

extern void (*op_hook)(const OpStep *step);

/* What the digit loops of int_from_decimal(), x_add() and int_to_decimal()
   do, for the --trace-int figure. NULL when nothing is tracing. */
typedef enum {
    INT_PARSE_CHUNK,    /* z = z * 10**text_len + chunk: z, nz, text */
    INT_PARSE_END,      /* the literal's int: z, nz, sign */
    INT_ADD_START,      /* |a| + |b|, with a the longer: a, na, b, nb */
    INT_ADD_DIGIT,      /* digit i of z is done, carry is the carry out */
    INT_ADD_END,        /* z, nz after int_normalize() */
    INT_DEC_DIGIT,      /* digit i of a was folded into z, the result in
                           base 10**9 so far */
    INT_DEC_END         /* the decimal text: text */
} IntStepKind;

typedef struct {
    IntStepKind kind;
    const digit *a, *b, *z;
    int64_t na, nb, nz, i;
    twodigits carry;
    int sign;
    const char *text;
    int text_len;
} IntStep;

extern void (*int_hook)(const IntStep *step);

/* What the str code does, for the --trace-str figure. NULL when nothing
   is tracing. */
typedef enum {
    STR_DECODE,     /* str_from_utf8() read utf8[0..utf8_len): its code
                       points have the largest maxchar, so the new str,
                       result, has that kind; result is filled */
    STR_CONCAT,     /* a + b: result is allocated with the larger kind
                       and filled, a's part widened if it must be */
    STR_HASH,       /* hash(a): computed, or read from the cache */
} StrStepKind;

typedef struct {
    StrStepKind kind;
    const Object *a, *b, *result;
    const char *utf8;
    int64_t utf8_len;
    uint32_t maxchar;
    bool cached;
} StrStep;

extern void (*str_hook)(const StrStep *step);

/* What a list's item array does, for the --trace-list figure. NULL when
   nothing is tracing. */
typedef enum {
    LIST_MADE,      /* a list display or a + made list, its items set */
    LIST_RESIZE,    /* list_resize(list, newsize): old_allocated before;
                       realloced says the array was reallocated */
    LIST_APPENDED,  /* the item is stored at index */
    LIST_POPPED,    /* the item at index was taken out */
    TUPLE_MADE,     /* a tuple display made list (a tuple) */
} ListStepKind;

typedef struct {
    ListStepKind kind;
    const Object *list;
    int64_t newsize, old_size, old_allocated, index;
    bool realloced;
    bool exact;     /* LIST_RESIZE by += on a list with no array: exactly
                       newsize slots, rounded up to an even number */
    int64_t allocated;  /* filled in by the trace: the room after the step */
} ListStep;

extern void (*list_hook)(const ListStep *step);

/* What the dict code does, for the --trace-dict figure. NULL when nothing
   is tracing. A step lists the table slots it looked at, in order, and
   what each held: an entry's number, DKIX_EMPTY or DKIX_DUMMY. */
typedef enum {
    DICT_MADE,      /* a dict display or {} made dict; log2_size is its
                       table's size, 0 if it has none yet */
    DICT_LOOKUP,    /* a search for key, for d[key], key in d, d[key] =
                       value or del d[key]: found is the entry, or
                       DKIX_EMPTY; slot is the last slot looked at */
    DICT_INSERT,    /* d[key] = value, after a search that did not find
                       it: entry found was added, and its number put in
                       slot, which find_empty_slot() chose; the probes
                       are find_empty_slot()'s */
    DICT_REPLACE,   /* d[key] = value, after a search that found it in
                       entry found: the value is replaced */
    DICT_DELETE,    /* del d[key], after a search that found it: entry
                       found is cleared, and slot becomes DKIX_DUMMY */
    DICT_RESIZE,    /* the table was rebuilt from old_log2 to log2_size
                       slots, for used items */
} DictStepKind;

#define DICT_PROBES 8           /* probes kept in a step; more are counted */

typedef struct {
    DictStepKind kind;
    const Object *dict, *key;
    int64_t hash;
    int64_t slots[DICT_PROBES], held[DICT_PROBES];
    int nprobes;                /* may exceed DICT_PROBES */
    int64_t last_held;          /* what the last slot looked at held */
    int64_t found, slot;
    int old_log2, log2_size;
    int64_t used;
} DictStep;

extern void (*dict_hook)(const DictStep *step);

#endif

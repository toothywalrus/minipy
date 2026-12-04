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

typedef struct TypeObject TypeObject;

/* The header. */
typedef struct {
    int64_t refcnt;             /* references to this object */
    TypeObject *type;
} Object;

/* A slot returns a new reference, or NULL with an error set (err_format),
   or, for the operators, a new reference to NotImplemented: "not for these
   operands", which lets the other operand's type try. */
typedef Object *(*BinaryFunc)(Object *a, Object *b);
typedef Object *(*UnaryFunc)(Object *a);
typedef int (*InquiryFunc)(Object *a);          /* 1, 0, or -1 on error */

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
    NumberMethods *as_number;   /* NULL: no number slots at all */
    RichCmpFunc richcompare;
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

extern TypeObject Type_Type, Int_Type, Bool_Type, Float_Type, NoneType_Type,
    NotImplementedType_Type;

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

Object *int_new(int64_t value);         /* a new reference */
Object *float_new(double value);        /* a new reference */

/* The int whose decimal digits are s[0..len), or NULL with an error set:
   a ValueError past 4300 digits, CPython's default limit. */
Object *int_from_decimal(const char *s, int len);

/* The int as a C double, rounded to nearest; false with an OverflowError
   set if it is too large. */
bool int_as_double(const Object *o, double *out);

/* Compare the int n with a finite double f exactly: -1, 0 or 1. */
int int_compare_double(const Object *n, double f);

/* The int's value if it fits in an int64_t; false if not. */
bool int_as_int64(const Object *o, int64_t *out);
Object *bool_from(bool b);              /* a new reference to True or False */

static inline Object *incref(Object *o)
{
    o->refcnt++;
    return o;
}

void object_dealloc(Object *o);

/* The dealloc slot of the static objects' types: their counts never reach
   0, so if one does, it stops the program. */
void static_dealloc(Object *self);

static inline void decref(Object *o)
{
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

/* Counting, for --refs: heap objects made and freed so far. */
extern int64_t objects_created, objects_freed;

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
    OP_TYPE_ERROR   /* both declined */
} OpStepKind;

typedef struct {
    OpStepKind kind;
    Object *v, *w, *result;
    size_t slot;
    const char *op_name;
    BinaryFunc fn;
    const TypeObject *type;     /* whose slot fn is (OP_SLOT_*, OP_CALLED) */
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

#endif

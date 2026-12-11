# Cycles every program has: a module's function refers to the module's
# dict, which refers to the function; a class is the first entry of its
# own __mro__.
def f():
    pass
class C:
    pass
print(f.__globals__ is globals(), globals()["f"] is f)
print(C.__mro__[0] is C)

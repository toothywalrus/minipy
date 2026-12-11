# How each function loads the variable it passes to sys.getrefcount():
# LOAD_FAST_BORROW pushes a reference the stack does not own.
import dis, sys
def f():
    c = [300]
    print("in a function:", sys.getrefcount(c))
for i in dis.get_instructions(f):
    if i.opname.startswith(("LOAD_FAST", "STORE_FAST")):
        print(i.opname, i.argval)

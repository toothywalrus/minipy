# Calls a function several times, reading sys.gettotalrefcount() (debug
# builds only) after each call, and prints how much the total grew from one
# call to the next, as CPython's test runner does with -R. The totals go
# into an array of C integers, so keeping them holds no references.
import array, ctypes, sys

def clean():
    xs = [1025]
    return len(xs)

def leaky():
    xs = [1025]
    ctypes.pythonapi.Py_IncRef(ctypes.py_object(xs))   # a planted leak
    return len(xs)

for f in (clean, leaky):
    totals = array.array("q", [0] * 6)
    for i in range(6):
        f()
        totals[i] = sys.gettotalrefcount()
    print(f.__name__, [totals[i + 1] - totals[i] for i in range(5)])

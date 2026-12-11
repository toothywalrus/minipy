# sys.getrefcount(x) counts the references to x, the argument's included.
import sys
a = [300]
print("module level:", sys.getrefcount(a))
b = [a, a]
print("in b twice:  ", sys.getrefcount(a))
del b
print("b deleted:   ", sys.getrefcount(a))

def f():
    c = [300]
    print("in a function:", sys.getrefcount(c))
f()
print("None:", sys.getrefcount(None), sys._is_immortal(None))

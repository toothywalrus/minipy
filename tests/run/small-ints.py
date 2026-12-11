# The small ints, -5 to 1024, are made once and shared: two computations
# that come to one of them give the same object, and outside the range
# each gives an object of its own. They are immortal, and sys.getrefcount()
# shows the count every immortal object has, 3 << 30.
import sys
n = 1000
a = n + 24
b = n + 24
print(a, a is b, sys._is_immortal(a))
a = n + 25
b = n + 25
print(a, a is b, sys._is_immortal(a))
a = n - 1005
b = n - 1005
print(a, a is b, sys._is_immortal(a))
a = n - 1006
b = n - 1006
print(a, a is b, sys._is_immortal(a))
print(sys.getrefcount(0), sys.getrefcount(None), sys.getrefcount(True))
print(sys.getrefcount(a), sys.getrefcount(n * n))
x = n * n
y = x
print(sys.getrefcount(x))
del y
print(sys.getrefcount(x))
print((n * 1024) // n is 1024 // 1, -(n - 995) is n - 1005)

# Constants: CPython makes each one once, when it compiles, and merges
# equal ones; minipy makes an object each time it evaluates one, unless
# it is a small int or an interned str. A str of one letter and the
# empty str are static and immortal in CPython.
import sys
a = 1025
b = 1025
print(a is b)
s = "two words"
t = "two words"
print(s is t)
print(sys._is_immortal("z"), sys._is_immortal(""))

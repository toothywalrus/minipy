# Interned strs: a constant made of letters, digits and underscores is
# interned, so equal constants are one object, mortal; a name's str is
# interned too, and immortal; sys.intern() interns any str, mortal. A str
# computed while the program runs is not interned until sys.intern().
import sys
s = "hello_world"
t = "hello_world"
print(s is t, sys._is_interned(s), sys._is_immortal(s))
h = "hello"
u = h + "_world"
print(u == s, u is s, sys._is_interned(u))
v = sys.intern(u)
print(v is s, sys._is_interned(v))
w = "two words"
print(sys._is_interned(w))
x = sys.intern(w)
print(x is w, sys._is_interned(w), sys._is_immortal(w))
y = "y"
print(sys._is_interned(y), sys._is_immortal(y))
d = {"key": 1}
k = "k"
key = k + "ey"
print(sys._is_immortal(key), sys._is_interned(key), d[key])
del s, t, v
print(sys._is_interned(h + "_world"))

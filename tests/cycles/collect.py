# gc.collect() after each kind of cycle in tests/cycles: it returns how
# many containers it found unreachable, and frees them.
import gc
a = [1, 2]
a.append(a)
del a
print(gc.collect())
a = [1]
b = [a]
a.append(b)
del a, b
print(gc.collect())
d = {"me": None}
d["me"] = d
t = ([d], 5)
d["t"] = t
del d, t
print(gc.collect())
print(gc.collect())

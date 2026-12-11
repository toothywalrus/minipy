# examples/gens.py with b and c deleted before d is made: the ring is
# garbage before the second collection of generation 0.
import gc
gc.set_threshold(3, 1)
keep = [[1], [2]]
a = [3]
a.append(a)
del a
b = []
c = [b]
b.append(c)
del b, c
d = {}
e = [4]
f = [5]
g = [6]
h = [7]
del d

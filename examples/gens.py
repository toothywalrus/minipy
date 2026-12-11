# Generations with small thresholds: generation 0 is collected once more
# than 3 containers have been made and not freed, and the collection
# after two of those is of generation 1 instead.
import gc
gc.set_threshold(3, 1)
keep = [[1], [2]]
a = [3]
a.append(a)
del a
b = []
c = [b]
b.append(c)
d = {}
del b, c
e = [4]
f = [5]
g = [6]
h = [7]
del d

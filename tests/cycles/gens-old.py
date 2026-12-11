# A cycle that is reachable when generation 0 is collected moves up to
# generation 1, and a collection of generation 0 no longer looks at it:
# once it is garbage, only a collection of generation 1 or 2 finds it.
import gc
gc.collect()
print(gc.get_count())
a = []
a.append(a)
print(gc.collect(0))
print(gc.get_count())
del a
print(gc.collect(0))
print(gc.collect(1))
print(gc.collect(1))
print(gc.get_count())
b = [1]
c = [b]
b.append(c)
print(gc.collect(1))
del b, c
print(gc.collect(1))
print(gc.collect(2))

# A tuple of ints in a garbage cycle: it holds no container, so it is not
# tracked, and gc.collect() counts only the list. It is freed with it.
import gc
a = [(1, 2)]
a.append(a)
del a
print(gc.collect())

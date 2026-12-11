# The cycle collector at work: inner is made before outer, and only outer
# refers to it; x and y refer to each other, and nothing else to either.
import gc
inner = [1]
outer = [inner]
del inner
x = [2]
y = [x]
x.append(y)
del x, y
print(gc.collect())

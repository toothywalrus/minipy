# examples/collect.py, with one more line: keep refers to x before the
# names go, so the cycle is reachable when gc.collect() runs.
import gc
inner = [1]
outer = [inner]
del inner
x = [2]
y = [x]
x.append(y)
keep = [x]
del x, y
print(gc.collect())

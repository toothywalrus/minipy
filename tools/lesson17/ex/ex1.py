import gc
gc.collect()
x = []
y = [x]
x.append(y)
gc.collect(0)
del y
print(gc.collect(0))
del x
print(gc.collect(0))
print(gc.collect(1))

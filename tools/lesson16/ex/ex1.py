import gc
x = []
y = (x, 7)
x.append(y)
z = [x]
del x, y
print(gc.collect())
del z
print(gc.collect())

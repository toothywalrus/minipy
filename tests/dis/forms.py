import gc
a = b = [1, 2]
a[0] += 1 if a else 2
print(1 < a[0] < 5, not a or 7)
b.append(gc.collect())
del a[0], b
t = -1, +1.0, True, 1

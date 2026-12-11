import gc
old = []
old.append(old)
gc.collect()
old.append([1])
del old
print(gc.collect(0))
print(gc.collect(2))

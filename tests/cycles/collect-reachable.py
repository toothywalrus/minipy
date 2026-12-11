# A cycle that a variable still reaches is not garbage; once the variable
# goes, it is.
import gc
a = [1]
b = [a]
a.append(b)
print(gc.collect())
del b
print(gc.collect())
a = None
print(gc.collect())

# A cycle through a tuple, which has no clear slot. The list is older, so
# the collector clears it first, and the tuple is freed by its count.
import gc
t = ([],)
t[0].append(t)
del t
print(gc.collect())

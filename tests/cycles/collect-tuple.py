# A cycle through a tuple, which has no clear slot: the collector clears
# the list, and the tuple, which it had moved back to the tracked list,
# is freed when the list lets go of it. A tuple of ints is not tracked.
import gc
t = ([],)
t[0].append(t)
u = (1, 2)
del t
print(gc.collect())
print(u)

# tests/cycles/self-list.py in CPython, with the collector switched off:
# the list's count, who refers to it, and what the collector finds once
# the name is gone. DEBUG_SAVEALL makes gc.collect() keep what it finds in
# gc.garbage instead of freeing it, so that it can be printed.
import gc, sys
gc.disable()
a = [1, 2]
a.append(a)
print(sys.getrefcount(a))
print([type(r).__name__ for r in gc.get_referrers(a)])
del a
gc.set_debug(gc.DEBUG_SAVEALL)
print(gc.collect(), gc.garbage)

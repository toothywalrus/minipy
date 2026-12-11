# Garbage that survives its own turn in delete_garbage(): the empty list
# and the tuple come first, and clearing the empty list drops nothing,
# while the tuple has no clear slot. Both go back to the tracked list,
# and both are freed when a, the list that holds itself and the tuple, is
# cleared.
import gc
t = ([],)
a = [t]
a.append(a)
del t, a
print(gc.collect())

# Three lists made in the order a, b, c, where b refers to a and c to b,
# and only the variable c names one. After subtract_refs() all three have
# gc_refs 0: their only references from outside the lists come from the
# variables' dict, itself a tracked container, which refers to c. So the
# scan finds the dict reachable and marks c, moves a and b to the
# unreachable list, reaches c and moves b back, then reaches b and moves
# a back. Nothing is garbage.
import gc
a = [1]
b = [a]
c = [b]
del a, b
print(gc.collect())
print(c)

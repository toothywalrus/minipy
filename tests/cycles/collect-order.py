# Three lists made in the order a, b, c, where b refers to a and c to b,
# and only c is named: after subtract_refs() their gc_refs are 0, 0 and 1.
# move_unreachable() moves a and b to the unreachable list, then finds c
# reachable and moves them back. Nothing is garbage.
import gc
a = [1]
b = [a]
c = [b]
del a, b
print(gc.collect())
print(c)

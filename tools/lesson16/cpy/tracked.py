# Which objects CPython's collector tracks: containers, and a tuple only
# if one of its items is a container, or might be one. A collection
# untracks a tuple that holds no tracked object.
import gc
print(gc.is_tracked(1025), gc.is_tracked("abc"), gc.is_tracked([]), gc.is_tracked({}))
t = ((1025,), "a")
print(gc.is_tracked((1025, "a")), gc.is_tracked(([],)), gc.is_tracked(t))
gc.collect()
print(gc.is_tracked(t))

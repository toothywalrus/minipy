# Breaking a cycle with a weak reference: a child refers to its parent
# through weakref.ref, which does not add to the parent's count. A list
# cannot be the target of a weak reference; an instance of a class can.
import gc, sys, weakref
gc.disable()

class Node:
    pass

parent = Node()
child = Node()
parent.children = [child]
child.parent = weakref.ref(parent)
print(sys.getrefcount(parent), child.parent() is parent)
del parent
print(child.parent())
print(gc.collect())
try:
    weakref.ref([])
except TypeError as e:
    print(e)

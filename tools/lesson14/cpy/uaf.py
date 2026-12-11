# A use after free from Python, for a debug build: p holds a second
# reference to a Node, and Py_DecRef() through ctypes gives it back twice.
# The first call frees the Node while p still points at it; the second
# reads the count of the freed Node.
import ctypes

class Node:
    pass

n = Node()
p = ctypes.py_object(n)
del n
ctypes.pythonapi.Py_DecRef(p)
ctypes.pythonapi.Py_DecRef(p)
print("not reached")

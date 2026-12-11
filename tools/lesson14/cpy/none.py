# Five Py_DecRef() calls too many on None, through ctypes: None is immortal,
# so Py_DECREF() leaves its count alone.
import ctypes, sys
for i in range(5):
    ctypes.pythonapi.Py_DecRef(ctypes.py_object(None))
print(sys.getrefcount(None), sys._is_immortal(None))

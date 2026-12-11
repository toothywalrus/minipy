# Leaks one reference to the list that sys.argv[1] displays: Py_IncRef()
# called through ctypes, with no Py_DecRef() to match it.
import ctypes, sys
ctypes.pythonapi.Py_IncRef(ctypes.py_object(eval(sys.argv[1])))

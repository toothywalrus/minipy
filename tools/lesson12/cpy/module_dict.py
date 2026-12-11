# What a module's variables live in, in CPython: the dict globals()
# returns, the same one STORE_NAME writes to.
import ctypes, sys
price = 20
g = globals()
print(type(g).__name__, g["price"])
g["tax"] = 3
print(tax)
del g["price"]
print("price" in g)
# The keys object's dk_kind, 10 bytes into it (Include/internal/pycore_dict.h):
# 1 is DICT_KEYS_UNICODE, the layout for a dict whose keys are all strs.
keys = ctypes.c_void_p.from_address(id(g) + 32).value
print("dk_kind", ctypes.c_uint8.from_address(keys + 10).value)
print([k for k in g if not k.startswith("__")])
print(sorted(k for k in g if k.startswith("__")))

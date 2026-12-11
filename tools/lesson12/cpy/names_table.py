# The same stores and the delete as examples/names.py, on a plain dict of
# str keys, with CPython's index table read after each one (the offsets
# are lesson 11's: keys at +32 in the dict, dk_log2_size at +8, the
# slots at +32 in the keys object, 1 byte each up to 128 slots).
import ctypes

def table(d):
    keys = ctypes.c_void_p.from_address(id(d) + 32).value
    log2 = ctypes.c_uint8.from_address(keys + 8).value
    slots = [ctypes.c_int8.from_address(keys + 32 + i).value for i in range(1 << log2)]
    return " ".join("." if s == -1 else "dummy" if s == -2 else str(s) for s in slots)

g = {}
g["price"] = 20;   print("price =", table(g))
g["tax"] = 3;      print("tax   =", table(g))
g["total"] = 23;   print("total =", table(g))
g["count"] = 2;    print("count =", table(g))
del g["tax"];      print("del   =", table(g))
g["text"] = "paid"; print("text  =", table(g))

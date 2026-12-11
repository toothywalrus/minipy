# CPython's own index table for the lesson's example, read from memory
# with ctypes after each statement. Offsets for 64-bit CPython 3.15, default
# build: ma_keys is 32 bytes into the dict (Include/cpython/dictobject.h);
# dk_log2_size is at 8, dk_usable at 16, dk_nentries at 24 and dk_indices
# at 32 into the keys object (Include/internal/pycore_dict.h).
import ctypes

def table(d):
    keys = ctypes.c_void_p.from_address(id(d) + 32).value
    log2 = ctypes.c_uint8.from_address(keys + 8).value
    usable = ctypes.c_ssize_t.from_address(keys + 16).value
    nentries = ctypes.c_ssize_t.from_address(keys + 24).value
    slots = [ctypes.c_int8.from_address(keys + 32 + i).value for i in range(1 << log2)]
    shown = " ".join("." if s == -1 else "dummy" if s == -2 else str(s) for s in slots)
    return f"{1 << log2:2} slots [{shown}]  usable {usable}, nentries {nentries}"

d = {}
d[5] = "five"
print("d[5] = ...   ", table(d))
d[13] = "thirteen"
print("d[13] = ...  ", table(d))
d[2] = "two"
print("d[2] = ...   ", table(d))
del d[5]
print("del d[5]     ", table(d))
d[21] = "twenty-one"
print("d[21] = ...  ", table(d))
d[7] = "seven"
print("d[7] = ...   ", table(d))
d[8] = "eight"
print("d[8] = ...   ", table(d))

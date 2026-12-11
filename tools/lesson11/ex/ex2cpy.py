# The same 100 rounds in CPython: the table's size, and how often the
# entries array was rebuilt (nentries going down), read with ctypes.
import ctypes, sys

def keys_fields(d):
    keys = ctypes.c_void_p.from_address(id(d) + 32).value
    return (ctypes.c_uint8.from_address(keys + 8).value,
            ctypes.c_ssize_t.from_address(keys + 24).value)

d = {}
rebuilt, sizes, last = 0, set(), 0
for _ in range(100):
    d[0] = 0
    log2, nentries = keys_fields(d)
    if nentries < last:
        rebuilt += 1
    last = nentries
    sizes.add(1 << log2)
    del d[0]
print(d, len(d), sys.getsizeof(d), "bytes;", "slots:", sorted(sizes), "; rebuilt", rebuilt, "times")

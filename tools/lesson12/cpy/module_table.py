# The size of the table behind this module's globals(), at the start and
# as variables are added: dk_log2_size is 8 bytes into the keys object,
# dk_usable 16 and dk_nentries 24 (Include/internal/pycore_dict.h).
import ctypes
def table():
    keys = ctypes.c_void_p.from_address(id(globals()) + 32).value
    return (1 << ctypes.c_uint8.from_address(keys + 8).value,
            ctypes.c_ssize_t.from_address(keys + 16).value,
            ctypes.c_ssize_t.from_address(keys + 24).value)
print(len(globals()), "names:", "%d slots, usable %d, nentries %d" % table())
v1 = v2 = v3 = v4 = v5 = 0
print(len(globals()), "names:", "%d slots, usable %d, nentries %d" % table())

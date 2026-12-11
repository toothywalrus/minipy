import ctypes

def table(d):
    keys = ctypes.c_void_p.from_address(id(d) + 32).value
    log2 = ctypes.c_uint8.from_address(keys + 8).value
    slots = [ctypes.c_int8.from_address(keys + 32 + i).value for i in range(1 << log2)]
    return " ".join("." if s == -1 else "dummy" if s == -2 else str(s) for s in slots)

d = {}
d[5] = "five"
d[13] = "thirteen"
d[2] = "two"
del d[5]
d[21] = "twenty-one"
d[7] = "seven"
d[8] = "eight"
d[24] = "twenty-four"
print(table(d))
print(d)

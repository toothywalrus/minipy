a = 1
b = 2
del a
a = 3
print(a, b)
print([k for k in globals() if not k.startswith("__")])

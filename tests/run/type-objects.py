# A type is an object, so it can be printed, compared and stored.
print(type(5), type(True), type(None))
print(type(type(5)), type(type(type(5))))
t = type(7)
print(t is int, type(True) is bool, type(int) is type, type(type) is type)
print(int, bool, type)

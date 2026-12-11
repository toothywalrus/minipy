# Variables live in a dict: assigned, read, deleted, assigned again.
a = 1
b = [a, a]
c = b
del b
print(a, c)
a = a + 1
b = "back"
print(a, b, c)
del a, c[0]
print(b, c)
x = y = z = 0
del (x, y), [z]
x = "again"
print(x)

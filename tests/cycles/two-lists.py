# Two lists that refer to each other.
a = [1]
b = [a]
a.append(b)
print(a, b)
del a, b

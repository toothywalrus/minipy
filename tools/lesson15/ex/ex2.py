a = [1]
b = [a]
a.append(b)
print(a, b)
b.pop()
del a, b

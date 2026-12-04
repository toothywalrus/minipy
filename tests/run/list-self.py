a = [1, 2]
a.append(a)
print(a, len(a))
b = [a, (a,)]
print(b)
a.pop()
print(a, b)

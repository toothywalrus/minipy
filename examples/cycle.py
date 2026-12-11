# Two lists that refer to each other, and a third that holds one of them.
a = [1]
b = [a]
a.append(b)
c = [a]
del a, b
c = None

# A cycle broken by hand before the last name goes: pop() takes the list
# out of itself, and the count reaches 0 when the variable is deleted.
a = [1, 2]
a.append(a)
a.pop()
print(a)
del a

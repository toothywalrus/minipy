# A list that contains itself: once the variable is gone, its count is 1,
# its own reference, and counting never frees it.
a = [1, 2]
a.append(a)
print(a, len(a))
del a

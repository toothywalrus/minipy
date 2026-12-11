# Dicts that live only inside a statement, and keys that all hash to 0,
# so that the last one looks at ten slots before it finds a free one.
print(1 in {1: 2})
x = {8: 1, 16: 2}[16]
m = 2 ** 61 - 1
d = {0: 0, m: 1, m * 2: 2, m * 3: 3, m * 4: 4, m * 5: 5, m * 6: 6, m * 7: 7, m * 8: 8}
d[m * 9] = 9
print(d[m * 9], len(d), x)

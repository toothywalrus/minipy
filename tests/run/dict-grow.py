# 100 keys in, most of them out again, and some back: the order is the
# order the remaining keys were added.
d = {}
i = 0
while i < 100:
    d[i] = i * i
    i += 1
print(len(d), d[99], 50 in d)
while i > 5:
    i -= 1
    if i != 42:
        del d[i]
print(d, len(d))
d[3] = "three"
d[200] = 200
d[-1] = -1
print(d)
big = {0: 0, 8: 8, 16: 16, 24: 24, 32: 32, 40: 40, 48: 48}
print(big, len(big))

# cpy/which.py for minipy, which has no callbacks: 100,000 lists kept,
# and --gc-stats to count the collections of each generation.
keep = []
n = 0
while n < 100000:
    keep.append([n])
    n = n + 1

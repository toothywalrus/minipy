# The object allocator: blocks handed out, freed and handed out again.
a = 1.5
b = 2.5
c = 3.5
del b
d = 4.5
n = 10 ** 20
del a, c
xs = [d, n]

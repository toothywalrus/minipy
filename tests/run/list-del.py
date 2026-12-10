# del of list items: the ones after move down.
xs = [10, 20, 30, 40, 50]
del xs[1]
print(xs)
del xs[-1], xs[0]
print(xs)
ys = [[1, 2], [3, 4]]
del ys[0][1], (ys[1][0])
print(ys)
d = {"a": [1, 2, 3]}
del d["a"][0]
print(d)

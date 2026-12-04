xs = [1, 2]
ys = xs
ys += [3]
print(xs, ys)
ys = ys + [4]
print(xs, ys)
zs = xs
zs *= 2
print(xs, zs)
zs *= 0
print(xs)
t = (1, 2)
u = t
u += (3,)
print(t, u)
xs = [1]
xs += xs
xs += (2, 3)
xs += "ab"
print(xs)
grid = [[0] * 2] * 2
grid[0][0] = 5
print(grid)
xs = [1, 2, 3]
xs[0] += 10
xs[-1] *= 2
print(xs)

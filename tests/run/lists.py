xs = [3, "a", 2.5, None, True]
print(xs, len(xs), xs[0], xs[-1], xs[-5])
print([], len([]), [[]], [[1, 2], [3]])
xs[1] = "b"
xs[-1] = False
print(xs)
print(xs.append(7), xs)
print(xs.pop(), xs.pop(0), xs.pop(-2), xs)
xs = [1, 2]
print(xs + [3], [0] * 3, 2 * [1, 2], [1] * 0, [1] * -2, [] * 5)
if xs:
    print("non-empty")
if not []:
    print("empty")
print(type(xs), type([]) is type(xs))
ys = [xs, xs]
xs.append(3)
print(ys)
print(repr(["it's", 'a "b"']), str([1.0, -0.0]))
n = 0
while len(xs) < 10:
    xs.append(n * n)
    n += 1
print(xs, len(xs))
while xs:
    xs.pop()
print(xs)

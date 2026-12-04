t = (1, "a", 2.5)
print(t, len(t), t[0], t[-1], (), (1,), ((1, 2), (3,)))
print(t + (4,), t + (), () + t, (0,) * 3, 2 * (1, 2), (1,) * 0)
print(type(t), type(()) is type(t))
u = (t, [1, 2])
u[1].append(3)
print(u)
print(hash((1, 2)), hash(()), hash((1,)), hash(("a", 1.5, None)), hash(((1, 2), (3,))))
print(hash((1, 2)) == hash((1.0, 2.0)), hash((True,)) == hash((1,)))
if ():
    print("never printed")
if (0,):
    print("a one-item tuple is true")

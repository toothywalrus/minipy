# A list, a tuple and a dict, each nested a million deep: freeing one
# gives back a reference to the next, a million frees one inside the other.
# not swept: three million statements, each a frame in every trace.
x = []
n = 0
while n < 1000000:
    x = [x]
    n = n + 1
x = ()
n = 0
while n < 1000000:
    x = (x,)
    n = n + 1
x = {}
n = 0
while n < 1000000:
    x = {n: x}
    n = n + 1
x = 0
print(n)

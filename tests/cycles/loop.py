# A thousand self-containing lists, each one left behind when the name is
# bound to the next.
# not swept
n = 0
while n < 1000:
    a = []
    a.append(a)
    n = n + 1
print(n)

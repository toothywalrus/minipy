i = 0
total = 0
while i < 10:
    i += 1
    if i % 2 == 0:
        continue
    if i > 7:
        break
    total += i
else:
    print(-1)
print(i, total)
n = 3
while n:
    n -= 1
else:
    print(n)

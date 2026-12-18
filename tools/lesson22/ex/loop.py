total = 0
n = 1000000
while n > 0:
    if n % 3 == 0 or n % 5 == 0:
        total = total + n
    n = n - 1
print(total)

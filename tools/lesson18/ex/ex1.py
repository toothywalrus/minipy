import sys
n = 512
print(n * 2 is n + n, n * 3 is n + n + n)
print(sys.getrefcount(n * 2), sys.getrefcount(n * 3))

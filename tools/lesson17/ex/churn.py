# A workload for the collector: 100,000 lists kept to the end, then
# 300,000 short-lived containers, a third of them in rings of two lists
# that only the collector can free.
import gc
keep = []
n = 0
while n < 100000:
    keep.append([n])
    n = n + 1
n = 0
while n < 100000:
    a = [n]
    b = [a]
    a.append(b)
    t = (n, a)
    n = n + 1
print(len(keep))

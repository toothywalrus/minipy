# churn.py without generations: the automatic collections are off, and
# the program asks for a full collection as often as generation 0's
# threshold of 2000 starts one in churn.py: every 2,000 lists kept, and
# every 1,000 rings, which leave two lists each.
import gc
gc.disable()
keep = []
n = 0
while n < 100000:
    keep.append([n])
    n = n + 1
    if n % 2000 == 0:
        gc.collect()
n = 0
while n < 100000:
    a = [n]
    b = [a]
    a.append(b)
    t = (n, a)
    n = n + 1
    if n % 1000 == 0:
        gc.collect()
print(len(keep))

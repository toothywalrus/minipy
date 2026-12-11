# Automatic collections with CPython's thresholds: 2,500 lists that each
# hold themselves, left behind one after the other. Generation 0 is
# collected once its count passes 2000, and the cycles are freed then,
# without a gc.collect().
# not swept: its --trace-collect and --trace-gens frames each list
# thousands of containers.
import gc
gc.collect()
n = 0
while n < 2500:
    a = []
    a.append(a)
    n = n + 1
print(gc.get_count())

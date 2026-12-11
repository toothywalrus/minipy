# A million lists, each freed by its count as soon as the next one is
# made: how many collections of generation 0 does that start?
import gc
before = gc.get_stats()[0]["collections"]
for i in range(1_000_000):
    x = [i]
print(gc.get_stats()[0]["collections"] - before)

# Which generation each of CPython's automatic collections takes while a
# program makes 100,000 lists and keeps them all: gc.callbacks is called
# at the start of every collection, with the generation in info.
import gc
print("counts at the start:", gc.get_count())
gens = []
def started(phase, info):
    if phase == "start":
        gens.append(str(info["generation"]))
gc.callbacks.append(started)
keep = []
for i in range(100_000):
    keep.append([i])
gc.callbacks.remove(started)
print(len(gens), "collections:", "".join(gens))

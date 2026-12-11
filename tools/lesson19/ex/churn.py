# Many short-lived objects, then many kept: how often does minipy ask for
# memory? --alloc-stats reports the allocator's work.
total = 0.0
i = 0
while i < 1000000:
    total = total + i * 0.5
    i = i + 1
print(total)
keep = []
i = 0
while i < 200000:
    keep.append([i * 1.5, str(i)])
    i = i + 1
print(len(keep))

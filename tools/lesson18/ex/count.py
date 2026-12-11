# Counting to 100,000 with a running total: how many int objects does
# minipy make? --refs reports the objects made and freed.
i = 0
total = 0
while i < 100000:
    total = total + i % 7
    i = i + 1
print(total)

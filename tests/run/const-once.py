# The compiler makes a constant once, so every turn of the loop meets the
# same object. The tree walker made a new one at each turn.
last = None
i = 0
while i < 3:
    big = 5000
    print(big is last, big is 5000)
    last = big
    i = i + 1

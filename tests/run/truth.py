# Truth: True, False and None are known; anything else asks its type's
# nb_bool slot (int's here), and an object whose type has none is true.
print(not 0, not 7, not None, not True, not int)
print(5 and None or 7, 0 or None, None and 1)
x = 3
while x:
    x -= 1
print(x if None else -x)

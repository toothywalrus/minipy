x = None
print(x, x is None, x is not None, x == None, None == 0, not x)
if x:
    print(1)
else:
    print(2)
y = x or 5
print(y, x and 5)

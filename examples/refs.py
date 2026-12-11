# Who holds a reference, and what happens when the last one goes.
a = [300]
b = [a, a]
del a
b = None

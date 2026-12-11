# A cycle through a dict, a tuple and a list: the dict holds a tuple that
# holds a list that holds the dict, and the dict also holds itself.
d = {"me": None}
d["me"] = d
t = ([d], 5)
d["t"] = t
print(len(d), len(t))
del d, t

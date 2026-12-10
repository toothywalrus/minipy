# A dict that holds itself is shown as {...} where it comes round again.
d = {"me": None}
d["me"] = d
print(d)
d["list"] = [d]
print(d)
d["me"] = 0
d["list"] = 0
print(d)

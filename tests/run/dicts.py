# Dicts: displays, items in and out, order, equality, truth.
d = {"one": 1, "two": 2}
d["three"] = 3
d["one"] = 10
print(d, len(d), d["two"])
del d["one"]
d["one"] = 1
print(d)
print("two" in d, "four" in d, "four" not in d)
print({1: "a", 1.0: "b", True: "c"})
print({1: 2} == {1: 2.0}, {1: 2, 3: 4} == {3: 4, 1: 2}, {1: 2} != {2: 1}, {} == {})
e = {(1, 2): "pair", (): "empty", None: "none", 2.5: "float"}
print(e[(1, 2)], e[()], e[None], e[2.5])
counts = {}
counts["a"] = 0
counts["a"] += 5
print(counts, not counts, not {})
nested = {"xs": [1, 2], "inner": {"k": "v"}}
nested["xs"] += [3]
nested["inner"]["k"] = "w"
print(nested, type(nested))

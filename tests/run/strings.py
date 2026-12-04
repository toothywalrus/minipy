# str: kinds, indexing, + and *, comparisons, str(), repr(), hash().
s = "pi"
t = s + " ≈ π"
print(t, len(t), hash(t))
print(hash(t))
print(repr(t), str(1.5) + str(True) + str(None), type("a"), str(str))
print("ab"[0], "ab"[-1], "ab" * 3, 2 * "xy", "" * 5, "a🐍" * 2, len("a🐍"))
print("b" > "abc", "a" < "ä", "é" < "π" < "🐍", "a" == "a", "a" != "b", "a" == 1)
print(hash(""), hash(-1), hash(2**61 - 1), hash(2**61), hash(1.5), hash(-0.5), hash(None), hash(True), hash(2.0) == hash(2))
print(repr("\x00\x7f\x80\xa0\xad é \U0001f40d'"), repr('"'), repr("'\""))
if "": print("no")
if "x": print("yes")
x = "a"
x += "b"
x *= 2
print(x, not "", hash(1e300), hash(-1e-300), hash(1e308 * 10), hash(-1e308 * 10))
print(len(""), len("naïve"), len("≈π"), len("🐍"), "naïve"[2], "a🐍b"[1], "a🐍b"[-1])
print("π" * 0 == "", "ab" + "" == "ab", "" + "cd", -3 * "ab" == "", "ab" * True)
print(hash("naïve"), hash("a🐍"), hash("abcdefghijklmnop"), hash("\x00"))
print("x", "ab\udc80\udcff", "y")

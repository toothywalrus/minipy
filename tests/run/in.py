# in and not in: sq_contains of the right operand.
xs = [1, 2.5, "a", (1, 2)]
print(1 in xs, 2.5 in xs, "a" in xs, (1, 2) in xs, 3 in xs, 1.0 in xs, True in xs)
print(3 in (1, 2, 3), 4 not in (1, 2, 3), [] in ([],), "b" in ("a",))
print("" in "abc", "bc" in "abc", "ac" in "abc", "π" in "≈π", "abc" in "ab")
print(1 in {1: 2}, 2 in {1: 2}, "k" not in {})
nan = 1e400 - 1e400
print(nan in [nan], nan == nan)

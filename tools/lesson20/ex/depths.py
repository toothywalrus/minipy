"""The deepest stack of an expression, by the shape of its brackets."""
left, right = "a", "a"
for n in range(1, 5):
    left, right = f"({left} + a)", f"(a + {right})"
    print(n, compile(left, "", "eval").co_stacksize, compile(right, "", "eval").co_stacksize, right)

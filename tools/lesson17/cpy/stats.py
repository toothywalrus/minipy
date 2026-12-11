# Runs a program in CPython, then prints what the collections of each
# generation did while it ran, from gc.get_stats(), in the format of
# minipy's --gc-stats: less what they had done before it started.
import gc, sys
before = gc.get_stats()
exec(compile(open(sys.argv[1]).read(), sys.argv[1], "exec"), {"__name__": "__main__"})
for i, (b, s) in enumerate(zip(before, gc.get_stats())):
    n = s["collections"] - b["collections"]
    print(f"[gc] generation {i}: {n} collection{'' if n == 1 else 's'}, "
          f"{s['candidates'] - b['candidates']} examined, "
          f"{s['collected'] - b['collected']} unreachable")

"""Random list operations through minipy and CPython.

    python3 tests/fuzz-list.py ./minipy SEED COUNT

COUNT random operations on one list, xs, each of them valid: append,
pop with and without an index, xs += a list, a tuple or a str, xs *= n,
xs += xs, an item assigned, or changed with *= (items are ints and
strs, and * by 1 or 2 works on both), and xs replaced by xs + a
list, by [v] * n, or by a display. Two checks:

1. Contents. The program prints xs after every operation; CPython and
   minipy (run with --refs, which must end with no object alive) must
   print the same lines.
2. Room. After every operation CPython prints len(xs) and how many item
   slots the list has, from sys.getsizeof(xs): the size of an empty list
   with no array, plus 8 bytes per slot (inferred from listobject.c, whose
   list___sizeof___impl() adds allocated * sizeof(PyObject *)). minipy's
   --trace-list draws a frame after each of the same statements, with the
   list's size and allocated fields; they must match. Displays are given a
   variable as their first item, because CPython compiles a display of
   three or more constants differently (see the lesson), and this check is
   about list_resize().

Then a second program of random lists and tuples, nested two deep, of
ints, floats and strs: ==, !=, <, <=, >, >= between pairs of them, and
hash() of each tuple that holds no list, with CPython under
PYTHONHASHSEED=0. Every line must match.
"""
import json
import os
import random
import re
import subprocess
import sys
import tempfile


def run(cmd, src, env=None):
    with tempfile.NamedTemporaryFile("w", suffix=".py", delete=False) as f:
        f.write(src)
    try:
        return subprocess.run(cmd + [f.name], capture_output=True, text=True, env=env)
    finally:
        os.unlink(f.name)


def ops(rng, count):
    """count statements on xs, each valid for the length xs will have."""
    out, n = [], 0
    for _ in range(count):
        r = rng.random()
        k = rng.randint(0, 12)
        items = ", ".join(str(rng.randint(0, 99)) for _ in range(k))
        if n > 300:
            r = 0.15            # pops until the list is smaller
        if r < 0.35:
            out.append(f"xs.append({rng.randint(0, 99)})")
            n += 1
        elif r < 0.5 and n:
            out.append("xs.pop()")
            n -= 1
        elif r < 0.58 and n:
            i = rng.randrange(-n, n)
            out.append(f"xs.pop({i})")
            n -= 1
        elif r < 0.66:
            out.append(f"xs += [{items}]")
            n += k
        elif r < 0.7:
            out.append(f"xs += ({items}{',' if k == 1 else ''})")
            n += k
        elif r < 0.73:
            s = "".join(rng.choice("abc") for _ in range(k))
            out.append(f"xs += {s!r}")
            n += k
        elif r < 0.76 and n < 60:
            m = rng.randint(-1, 4)
            out.append(f"xs *= {m}")
            n = n * max(m, 0)
        elif r < 0.78 and n < 100:
            out.append("xs += xs")
            n *= 2
        elif r < 0.82 and n:
            i = rng.randrange(-n, n)
            out.append(f"xs[{i}] = {rng.randint(0, 99)}")
        elif r < 0.84 and n:
            i = rng.randrange(-n, n)
            out.append(f"xs[{i}] *= {rng.randint(1, 2)}")
        elif r < 0.87:
            out.append(f"xs = xs + [{items}]")
            n += k
        elif r < 0.9:
            m = rng.randint(0, 40)
            out.append(f"xs = [v] * {m}")
            n = m
        elif r < 0.93:
            out.append(f"xs = [v{', ' if k else ''}{items}]")
            n = k + 1
        elif r < 0.96:
            out.append("xs = []")
            n = 0
        else:
            out.append(f"xs.append({rng.randint(0, 99)})")
            n += 1
    return out


def rand_value(rng, depth):
    r = rng.random()
    if depth < 2 and r < 0.3:
        items = [rand_value(rng, depth + 1) for _ in range(rng.randint(0, 3))]
        if rng.random() < 0.5:
            return "[" + ", ".join(items) + "]"
        return "(" + ", ".join(items) + ("," if len(items) == 1 else "") + ")"
    if r < 0.6:
        return str(rng.randint(-3, 3))
    if r < 0.8:
        return rng.choice(["0.5", "1.0", "-2.0", "1e400", "3.0"])
    return repr(rng.choice(["a", "b", "ab", ""]))


def comparable(a, b):
    """Whether Python can order a and b without a TypeError."""
    try:
        a < b, a <= b, a > b, a >= b
        return True
    except TypeError:
        return False


def main():
    exe, seed, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    rng = random.Random(seed)
    differ = 0

    # 1. Contents, after every operation.
    lines = ops(rng, count)
    show = "v = 7\nxs = []\n" + "".join(f"{l}\nprint(xs)\n" for l in lines)
    want = run(["python3"], show)
    got = run([exe, "--refs"], show)
    if want.returncode:
        print("CPython failed:", want.stderr.strip().splitlines()[-1])
        sys.exit(1)
    if want.stdout != got.stdout:
        w, g = want.stdout.splitlines(), got.stdout.splitlines()
        for i, (x, y) in enumerate(zip(w, g)):
            if x != y:
                print(f"DIFFERS after {lines[i]}:\n  CPython {x}\n  minipy  {y}")
                differ += 1
                break
        if len(w) != len(g):
            print(f"line counts differ: CPython {len(w)}, minipy {len(g)}: {got.stderr.strip()}")
            differ += 1
    if not re.search(r"\[refs\] 0 objects alive: .*; static objects back to their "
                     r"starting counts\n\Z", got.stderr):
        print("objects left alive:", got.stderr.splitlines()[-1:])
        differ += 1

    # 2. Room, after every operation.
    probe = ("import sys\nE = sys.getsizeof([])\nv = 7\nxs = []\n" +
             "".join(f"{l}\nprint(len(xs), (sys.getsizeof(xs) - E) // 8)\n" for l in lines))
    want = run(["python3"], probe).stdout.splitlines()
    traced = "v = 7\nxs = []\n" + "".join(f"{l}\n" for l in lines)
    frames = json.loads(run([exe, "--trace-list"], traced).stdout)["frames"][2:]
    have = []
    for f in frames:
        row = next(r for r in f["rows"] if "xs" in r["label"].split(", "))
        v = {fd["n"]: fd["v"] for fd in row["fields"]}
        have.append(f"{v['size']} {v['allocated']}")
    resized = 0
    for i, (x, y) in enumerate(zip(want, have)):
        if x != y and differ < 20:
            print(f"ROOM DIFFERS after {lines[i]}: CPython {x}, minipy {y}")
            differ += 1
        if i and x.split()[1] != want[i - 1].split()[1]:
            resized += 1
    if len(want) != len(have):
        print(f"room: CPython {len(want)} lines, minipy {len(have)} frames")
        differ += 1

    # 3. Comparisons and hashes of nested lists and tuples.
    values = [rand_value(rng, 0) for _ in range(count // 4)]
    out = []
    for k, a in enumerate(values):
        b = values[(k + 1) % len(values)]
        if comparable(eval(a), eval(b)):
            out.append(f"print({a} == {b}, {a} != {b}, {a} < {b}, {a} <= {b}, {a} > {b}, "
                       f"{a} >= {b})")
        else:
            out.append(f"print({a} == {b}, {a} != {b})")
        try:
            hash(eval(a))
            out.append(f"print(hash({a}))")
        except TypeError:
            pass
    src = "\n".join(out) + "\n"
    want = run(["python3"], src, dict(os.environ, PYTHONHASHSEED="0"))
    got = run([exe, "--refs"], src)
    for i, (x, y) in enumerate(zip(want.stdout.splitlines(), got.stdout.splitlines())):
        if x != y:
            print(f"DIFFERS {out[i]}:\n  CPython {x}\n  minipy  {y}")
            differ += 1
    if len(want.stdout.splitlines()) != len(out) or want.stdout.count("\n") != \
            got.stdout.count("\n"):
        print("comparison line counts differ:", got.stderr.strip()[-200:])
        differ += 1

    print(f"seed {seed}: {count} operations ({resized} changed the room), "
          f"{len(out)} comparison and hash lines: {differ} differ")
    sys.exit(1 if differ else 0)


if __name__ == "__main__":
    main()

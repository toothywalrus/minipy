"""Random large ints through minipy's arithmetic and CPython's.

    python3 tests/fuzz-int.py ./minipy SEED COUNT

COUNT pairs of ints, of up to about 1,500 bits and either sign, some random
and some at the edges of the digits (2**30k - 1, 2**30k, 2**30k + 1,
digits all ones, a top digit of 1), and some a just below a multiple of
b, so that carries, borrows and both corrections of a quotient digit in
long division happen. For each pair minipy prints a + b,
a - b, a * b, a // b, a % b, a & b, a | b, a ^ b, a << s, a >> s,
a < b and a == b, and, where CPython's a / b is 0.0 for a == 0 or a normal
double (not subnormal, and no OverflowError), a / b; and a compared with
float(b) when that is finite. One program, run with --refs; CPython
computes the same, and every line must match, with no object left alive
at the end.
"""
import random
import re
import subprocess
import sys
import tempfile


def edge(rng):
    k = rng.randint(1, 40)
    return rng.choice([2**(30 * k) - 1, 2**(30 * k), 2**(30 * k) + 1,
                       (2**(30 * k) - 1) // (2**30 - 1) * rng.randint(1, 2**30 - 1),
                       2**(30 * k - 1), 2**(30 * k - 1) - 1])


def number(rng):
    v = edge(rng) if rng.random() < 0.3 else rng.getrandbits(rng.randint(1, 1200))
    return -v if rng.random() < 0.4 else v


def main():
    exe, seed, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    rng = random.Random(seed)
    lines, want = [], []
    for _ in range(count):
        a, b, s = number(rng), number(rng), rng.randint(0, 200)
        if b == 0:
            b = 1
        if rng.random() < 0.3:
            a = b * rng.getrandbits(rng.randint(1, 300)) - rng.randint(1, 2**20)
        lines.append(f"a = {a}\nb = {b}\n"
                     f"print(a + b, a - b, a * b, a // b, a % b)\n"
                     f"print(a & b, a | b, a ^ b, a << {s}, a >> {s}, a < b, a == b)\n")
        want.append(f"{a + b} {a - b} {a * b} {a // b} {a % b}")
        want.append(f"{a & b} {a | b} {a ^ b} {a << s} {a >> s} {a < b} {a == b}")
        try:
            q = a / b
        except OverflowError:
            q = None
        if q is not None and (a == 0 or abs(q) >= 2**-1022):
            lines.append(f"print(a / b)\n")
            want.append(repr(q))
        try:
            f = float(b)
        except OverflowError:
            f = None
        if f is not None:
            lines.append(f"f = {f!r}\nprint(a < f, a == f, a > f, f < a)\n")
            want.append(f"{a < f} {a == f} {a > f} {f < a}")
    with tempfile.NamedTemporaryFile("w", suffix=".py", delete=False) as f:
        f.write("".join(lines))
    r = subprocess.run([exe, "--refs", f.name], capture_output=True, text=True)
    got = r.stdout.splitlines()
    differ = sum(1 for x, y in zip(want, got) if x != y) + abs(len(want) - len(got))
    leak = not re.search(r"\[refs\] 0 objects alive: .*; static objects back to their "
                         r"starting counts\n\Z", r.stderr)
    for x, y in zip(want, got):
        if x != y:
            print(f"DIFFERS: want {x[:120]}..., minipy {y[:120]}...")
            break
    print(f"seed {seed}: {count} pairs, {len(want)} lines: {differ} differ"
          f"{', objects left alive' if leak else ''}")
    sys.exit(1 if differ or leak else 0)


if __name__ == "__main__":
    main()

"""Random strs through minipy and CPython.

    python3 tests/fuzz-str.py ./minipy SEED COUNT

COUNT random strs of up to 12 code points, drawn from ASCII, the rest of
Latin-1, the rest of the Basic Multilingual Plane (surrogates included)
and the planes above it, so that every kind and every widening happens.
Each is written as a literal with ascii(), whose escapes minipy reads.
For each str s and the next one, t, one program prints repr(s), len(s),
hash(s), s + t, s * n for n from -1 to 3, s[i] and s[-i - 1] for each i,
s == t, s < t, s >= t, and s itself where CPython can write it. CPython
runs the same program with PYTHONHASHSEED=0, which keys its str hash as
minipy's is keyed; every line must match, and minipy, run with --refs,
must end with no object left alive. Then, in a program each, an index
one past either end, which must fail with the same IndexError.
"""
import os
import random
import re
import subprocess
import sys
import tempfile

RANGES = [(0x20, 0x7E), (0x00, 0x1F), (0x80, 0xFF), (0x100, 0xFFFF), (0xD800, 0xDFFF),
          (0x10000, 0x10FFFF)]


def rand_str(rng):
    n = rng.randint(0, 12)
    # Most strs keep to one or two ranges, so that each kind is common.
    ranges = rng.sample(RANGES, rng.randint(1, 2))
    return "".join(chr(rng.randint(*rng.choice(ranges))) for _ in range(n))


def writable(s):
    """CPython 3.15 writes to stdout in UTF-8 mode with surrogateescape."""
    return all(not (0xD800 <= ord(c) <= 0xDFFF) or 0xDC80 <= ord(c) <= 0xDCFF for c in s)


def run(cmd, src, env=None):
    with tempfile.NamedTemporaryFile("w", suffix=".py", delete=False, encoding="ascii") as f:
        f.write(src)
    try:
        return subprocess.run(cmd + [f.name], capture_output=True, env=env)
    finally:
        os.unlink(f.name)


def error_line(stderr):
    text = stderr.decode("utf-8", "replace").strip()
    m = re.search(r"error: (.*)", text)
    return m.group(1) if m else text.splitlines()[-1] if text else ""


def main():
    exe, seed, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    rng = random.Random(seed)
    strs = [rand_str(rng) for _ in range(count)]
    lines = []
    for k, s in enumerate(strs):
        t = strs[(k + 1) % count]
        a, b = ascii(s), ascii(t)
        lines.append(f"print(repr({a}), len({a}), hash({a}))")
        lines.append(f"print(repr({a} + {b}), {a} == {b}, {a} < {b}, {a} >= {b})")
        lines.append("print(" + ", ".join(f"repr({a} * {n})" for n in range(-1, 4)) + ")")
        if s:
            lines.append("print(" + ", ".join(f"repr({a}[{i}]), repr({a}[{-i - 1}])"
                                              for i in range(len(s))) + ")")
        if writable(s):
            lines.append(f"print({a})")
    src = "\n".join(lines) + "\n"
    env = dict(os.environ, PYTHONHASHSEED="0")
    want = run(["python3"], src, env)
    got = run([exe, "--refs"], src)
    differ = 0
    if want.returncode != 0:
        print("CPython failed:", error_line(want.stderr))
        sys.exit(1)
    w, g = want.stdout.split(b"\n"), got.stdout.split(b"\n")
    for i, (x, y) in enumerate(zip(w, g)):
        if x != y:
            print(f"DIFFERS {lines[i]}:\n  CPython {x!r}\n  minipy  {y!r}")
            differ += 1
    if len(w) != len(g):
        print(f"line counts differ: CPython {len(w)}, minipy {len(g)}: "
              f"{error_line(got.stderr)}")
        differ += 1
    if not re.search(rb"\[refs\] 0 objects alive: .*; static objects back to their "
                     rb"starting counts\n\Z", got.stderr):
        print("objects left alive:", got.stderr.splitlines()[-1:])
        differ += 1
    # An index just past each end.
    errors = 0
    for s in strs[:50]:
        for i in (len(s), -len(s) - 1):
            src = f"print({ascii(s)}[{i}])\n"
            e1 = error_line(run(["python3"], src).stderr)
            e2 = error_line(run([exe], src).stderr)
            errors += 1
            if e1 != e2:
                print(f"DIFFERS {src.strip()}: CPython {e1!r}, minipy {e2!r}")
                differ += 1
    kinds = [0, 0, 0, 0]
    for s in strs:
        m = max(map(ord, s), default=0)
        kinds[0 if m < 0x80 else 1 if m < 0x100 else 2 if m < 0x10000 else 3] += 1
    print(f"seed {seed}: {count} strs ({kinds[0]} ASCII, {kinds[1]} Latin-1, "
          f"{kinds[2]} two-byte, {kinds[3]} four-byte), {len(lines)} lines and "
          f"{errors} index errors: {differ} differ")
    sys.exit(1 if differ else 0)


if __name__ == "__main__":
    main()

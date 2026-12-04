"""Random doubles through minipy's float repr and CPython's.

    python3 tests/fuzz-float.py ./minipy SEED COUNT

COUNT doubles made from random bits (no inf or nan), and as many quotients
of random ints, each written as a literal with CPython's repr(), which is
the shortest string that reads back as the same double. minipy reads each
literal and prints its repr; every line must be the literal itself.
"""
import random
import struct
import subprocess
import sys
import tempfile


def main():
    exe, seed, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    rng = random.Random(seed)
    want = []
    while len(want) < count:
        x = struct.unpack("<d", struct.pack("<Q", rng.getrandbits(64)))[0]
        if x == x and abs(x) != float("inf"):
            want.append(repr(abs(x)))
    for _ in range(count):
        want.append(repr(rng.randint(1, 10**rng.randint(1, 30)) / rng.randint(1, 10**rng.randint(1, 30))))
    with tempfile.NamedTemporaryFile("w", suffix=".py", delete=False) as f:
        f.write("".join(f"print({w})\n" for w in want))
    got = subprocess.run([exe, f.name], capture_output=True, text=True).stdout.splitlines()
    differ = [(w, g) for w, g in zip(want, got) if w != g] + [None] * abs(len(want) - len(got))
    for d in differ[:5]:
        print("DIFFERS", d)
    print(f"seed {seed}: {len(want)} floats: {len(differ)} differ")
    sys.exit(1 if differ else 0)


if __name__ == "__main__":
    main()

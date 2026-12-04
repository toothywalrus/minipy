"""Random number expressions through minipy's evaluator and CPython's.

    python3 tests/fuzz-eval.py ./minipy SEED COUNT

Each expression is a random tree of ints (small ones, and ones of 64 to a
few hundred bits), floats, every operator minipy's evaluator runs,
comparisons, and, or, not and conditionals, written with full parentheses
so that only evaluation is tested, not precedence.

A small reference evaluator here walks the same tree with Python's own
numbers, in the order minipy evaluates, and notes two things. Where
minipy must stop with an error of its own (a negative number to a
fractional power, which is a complex number in CPython) it expects that
error. And where minipy is allowed to differ, or a result would be too
large to be worth computing, it drops the expression:

  - an int / int whose result is subnormal (nonzero and below 2**-1022),
    which minipy may round twice;
  - an int result of more than 20,000 bits, or a shift by more than that.

Every other expression must give the same value in both, printed with
repr(), or stop with the same exception and message. The reference must
also agree with CPython's own eval(). minipy runs with --refs, and every
run must end with no object left alive and the static objects back to
their starting counts.
"""
import math
import os
import random
import re
import subprocess
import sys
import tempfile
import warnings

BINOPS = ["+", "-", "*", "/", "//", "%", "**", "<<", ">>", "&", "|", "^"]
CMPOPS = ["==", "!=", "<", "<=", ">", ">="]
INTS = [0, 1, 2, 3, 5, 7, 10, 13, 64, 100, 1000, 2**30 - 1, 2**30, 2**31, 3037000500,
        2**62, 2**63 - 1, 2**63, 2**64 + 1, 10**20, 3**50, 2**100 - 1, 10**40 + 7,
        7**120]
FLOATS = ["0.5", "1.5", "2.0", "0.1", "3.25", "1e10", "1e-3", "1e300", "0.0", "123.456"]
BITS = 20000


class Stop(Exception):
    """minipy stops here: message as minipy prints it after 'error: '."""


class Skip(Exception):
    """minipy may differ here, or the value is too large: drop it."""


def gen(rng, depth):
    if depth == 0 or rng.random() < 0.25:
        r = rng.random()
        if r < 0.2:
            return ("num", rng.choice(FLOATS))
        if r < 0.45:
            return ("num", str(rng.choice(INTS)))
        return ("num", str(rng.randint(0, 20)))
    r = rng.random()
    if r < 0.55:
        return ("bin", rng.choice(BINOPS), gen(rng, depth - 1), gen(rng, depth - 1))
    if r < 0.7:
        return ("un", rng.choice(["-", "+", "~", "not"]), gen(rng, depth - 1))
    if r < 0.82:
        n = rng.randint(1, 3)
        return ("cmp", [rng.choice(CMPOPS) for _ in range(n)],
                [gen(rng, depth - 1) for _ in range(n + 1)])
    if r < 0.93:
        return ("bool", rng.choice(["and", "or"]), [gen(rng, depth - 1) for _ in range(rng.randint(2, 3))])
    return ("if", gen(rng, depth - 1), gen(rng, depth - 1), gen(rng, depth - 1))


def text(n):
    k = n[0]
    if k == "num":
        return n[1]
    if k == "bin":
        return f"({text(n[2])} {n[1]} {text(n[3])})"
    if k == "un":
        return f"(not {text(n[2])})" if n[1] == "not" else f"({n[1]}{text(n[2])})"
    if k == "cmp":
        s = text(n[2][0])
        for op, e in zip(n[1], n[2][1:]):
            s += f" {op} {text(e)}"
        return f"({s})"
    if k == "bool":
        return "(" + f" {n[1]} ".join(text(v) for v in n[2]) + ")"
    return f"({text(n[2])} if {text(n[1])} else {text(n[3])})"


def is_int(v):
    return isinstance(v, int)


def check(v):
    if is_int(v) and v.bit_length() > BITS:
        raise Skip()
    return v


def binop(op, a, b):
    if op == "/" and is_int(a) and is_int(b) and b != 0:
        try:
            q = a / b
        except OverflowError:
            q = 1.0
        if q != 0 and abs(q) < 2**-1022:
            raise Skip()
    if op == "**":
        if is_int(a) and is_int(b) and b > 0 and abs(a) >= 2 and b * a.bit_length() > BITS:
            raise Skip()
        if a < 0 and isinstance(b, float) and math.isfinite(b) and b != math.floor(b):
            raise Stop("complex numbers are not supported: a negative number to a "
                       "fractional power")
    if op == "<<" and is_int(a) and is_int(b) and a != 0 and b > BITS:
        raise Skip()
    return check(eval(f"a {op} b"))


def compare(op, a, b):
    return eval(f"a {op} b")


def ref(n):
    """Walk the tree as minipy does, with Python's numbers."""
    k = n[0]
    if k == "num":
        return eval(n[1])
    if k == "bin":
        a = ref(n[2])
        b = ref(n[3])
        return binop(n[1], a, b)
    if k == "un":
        a = ref(n[2])
        if n[1] == "not":
            return not a
        return check(eval(f"{n[1]}a"))
    if k == "cmp":
        a = ref(n[2][0])
        for op, e in zip(n[1], n[2][1:]):
            b = ref(e)
            if not compare(op, a, b):
                return False
            a = b
        return True
    if k == "bool":
        for e in n[2]:
            v = ref(e)
            if (n[1] == "and") == (not v):
                return v
        return v
    return ref(n[2]) if ref(n[1]) else ref(n[3])


ERRORS = (ZeroDivisionError, ValueError, TypeError, OverflowError)
LEAK_FREE = re.compile(r"\[refs\] 0 objects alive: .*; static objects back to their "
                       r"starting counts\n\Z")
leaks = 0


def outcome(f):
    """("value", value, repr) or ("error", "Name: message") of calling f. The
    repr of an int past 4300 digits is a ValueError, in print() too."""
    try:
        v = f()
        return ("value", v, repr(v))
    except ERRORS as e:
        return ("error", f"{type(e).__name__}: {e}")


def run_minipy(exe, src):
    """Run src with --refs; count a run that leaves objects behind."""
    global leaks
    with tempfile.NamedTemporaryFile("w", suffix=".py", delete=False) as f:
        f.write(src)
    try:
        r = subprocess.run([exe, "--refs", f.name], capture_output=True, text=True)
    finally:
        os.unlink(f.name)
    if not LEAK_FREE.search(r.stderr):
        print(f"LEAK in {src!r}: {r.stderr.splitlines()[-1:]}")
        leaks += 1
    m = re.search(r"error: (.*)", r.stderr)
    return r.stdout, (m.group(1) if m else None)


def main():
    exe, seed, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    rng = random.Random(seed)
    warnings.simplefilter("ignore")         # ~True is deprecated in 3.15
    values, errors = [], []
    tally = {"int": 0, "big": 0, "float": 0, "bool": 0, "error": 0, "complex": 0,
             "dropped": 0}
    differ = 0
    for _ in range(count):
        tree = gen(rng, rng.randint(1, 4))
        src = text(tree)
        try:
            want = outcome(lambda: ref(tree))
        except Skip:
            tally["dropped"] += 1
            continue
        except Stop as e:
            want = ("stop", str(e))
        if want[0] != "stop":
            got = outcome(lambda: eval(src))
            if got[0] != want[0] or got[-1] != want[-1]:
                print(f"REFERENCE != CPython for {src}: {want} {got}")
                differ += 1
                continue
        if want[0] == "value":
            v = want[1]
            values.append((src, want[2]))
            if isinstance(v, bool):
                tally["bool"] += 1
            elif is_int(v):
                tally["int"] += 1
                tally["big"] += abs(v) >= 2**63
            else:
                tally["float"] += 1
        else:
            errors.append((src, want[1]))
            tally["complex" if want[0] == "stop" else "error"] += 1
    # Every expression with a value, in one program.
    out, err = run_minipy(exe, "".join(f"print({s})\n" for s, _ in values))
    got = out.splitlines()
    if err or len(got) != len(values):
        print(f"minipy failed on the values program: {err}")
        differ += 1
    for (s, v), line in zip(values, got):
        if line != v:
            print(f"DIFFERS {s}: want {v}, minipy {line}")
            differ += 1
    # Each expression with an error, in a program of its own.
    for s, msg in errors:
        out, err = run_minipy(exe, f"print({s})\n")
        if out or err != msg:
            print(f"DIFFERS {s}: want {msg!r}, minipy {err!r} {out!r}")
            differ += 1
    print(f"seed {seed}: {count} expressions: {tally['int']} ints ({tally['big']} past 64 "
          f"bits), {tally['float']} floats, {tally['bool']} bools, {tally['error']} "
          f"exceptions, {tally['complex']} complex, {tally['dropped']} dropped; "
          f"{differ} differ, {leaks} runs with objects left alive")
    sys.exit(1 if differ or leaks else 0)


if __name__ == "__main__":
    main()

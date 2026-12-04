"""Random integer expressions through minipy's evaluator and CPython's.

    python3 tests/fuzz-eval.py ./minipy SEED COUNT

Each expression is a random tree of ints, every operator minipy's
evaluator runs, comparisons, and, or, not and conditionals, written with
full parentheses so that only evaluation is tested, not precedence.

A small reference evaluator here walks the same tree with Python's own
arithmetic, in the order minipy evaluates, and notes where minipy must
stop: a value outside 64 bits (an OverflowError that CPython would not
raise) or a negative power of a non-zero int (a float in CPython). Where
neither happens, the reference must agree with CPython's eval() on the
value or the exception, and minipy must print the same value or stop
with the same exception and message. Comparisons and not give True or
False; an operator on them gives an int in minipy, as bool has no
operators of its own yet (lesson 7), so True & True prints 1, where
CPython prints True. The check against CPython compares int() of the
two, which sees past that. Where one
happens, minipy must stop with its own error at that point. minipy runs
with --refs, and every run must end with no object left alive and the
static objects back to their starting counts.
"""
import os
import random
import re
import subprocess
import sys
import tempfile
import warnings

LO, HI = -2**63, 2**63 - 1
BINOPS = ["+", "-", "*", "//", "%", "**", "<<", ">>", "&", "|", "^"]
CMPOPS = ["==", "!=", "<", "<=", ">", ">="]
CONSTS = [0, 1, 2, 3, 5, 7, 10, 13, 64, 100, 1000, 2**31, 3037000499, 3037000500,
          2**62, 2**63 - 1]


class Stop(Exception):
    """minipy stops here: message as minipy prints it after 'error: '."""


def gen(rng, depth):
    if depth == 0 or rng.random() < 0.25:
        return ("num", rng.choice(CONSTS) if rng.random() < 0.3 else rng.randint(0, 20))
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
        return str(n[1])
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


def fit(v):
    if not LO <= v <= HI:
        raise Stop("OverflowError: result does not fit in 64 bits")
    return v


def binop(op, a, b):
    if op == "**":
        if b < 0:
            if a == 0:
                raise ZeroDivisionError("zero to a negative power")
            raise Stop("a negative power is not supported yet: it makes a float")
        if abs(a) >= 2 and b > 64:
            raise Stop("OverflowError: result does not fit in 64 bits")
    if op == "<<":
        if b < 0:
            raise ValueError("negative shift count")
        if a != 0 and b > 64:
            raise Stop("OverflowError: result does not fit in 64 bits")
    return fit(int(eval(f"a {op} b")))


def ref(n):
    """Walk the tree as minipy does, with Python's ints."""
    k = n[0]
    if k == "num":
        return fit(n[1])
    if k == "bin":
        a = ref(n[2])
        b = ref(n[3])
        return binop(n[1], a, b)
    if k == "un":
        a = ref(n[2])
        if n[1] == "not":
            return not a
        return fit({"-": -a, "+": int(a), "~": ~a}[n[1]])
    if k == "cmp":
        a = ref(n[2][0])
        for op, e in zip(n[1], n[2][1:]):
            b = ref(e)
            if not eval(f"a {op} b"):
                return False
            a = b
        return True
    if k == "bool":
        for e in n[2]:
            v = ref(e)
            if (n[1] == "and") == (v == 0):
                return v
        return v
    return ref(n[2]) if ref(n[1]) else ref(n[3])


LEAK_FREE = re.compile(r"\[refs\] 0 objects alive: .*; static objects back to their "
                       r"starting counts\n\Z")
leaks = 0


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
    tally = {"value": 0, "ZeroDivisionError": 0, "ValueError": 0, "overflow": 0,
             "negative power": 0}
    differ = 0
    for _ in range(count):
        tree = gen(rng, rng.randint(1, 4))
        src = text(tree)
        try:
            want = ("value", ref(tree))
        except Stop as e:
            want = ("stop", str(e))
        except (ZeroDivisionError, ValueError) as e:
            want = ("error", f"{type(e).__name__}: {e}")
        if want[0] != "stop":
            # The reference must agree with CPython itself.
            try:
                got = ("value", int(eval(src)))
            except (ZeroDivisionError, ValueError) as e:
                got = ("error", f"{type(e).__name__}: {e}")
            if got != (want[0], int(want[1]) if want[0] == "value" else want[1]):
                print(f"REFERENCE != CPython for {src}: {want} {got}")
                differ += 1
                continue
        if want[0] == "value":
            values.append((src, want[1]))
            tally["value"] += 1
        else:
            errors.append((src, want[1]))
            key = want[1].split(":")[0]
            tally["overflow" if "Overflow" in key else
                  "negative power" if "negative power" in want[1] else key] += 1
    # Every expression with a value, in one program.
    out, err = run_minipy(exe, "".join(f"print({s})\n" for s, _ in values))
    got = out.splitlines()
    if err or len(got) != len(values):
        print(f"minipy failed on the values program: {err}")
        differ += 1
    for (s, v), line in zip(values, got):
        if line != str(v):
            print(f"DIFFERS {s}: want {v}, minipy {line}")
            differ += 1
    # Each expression with an error, in a program of its own.
    for s, msg in errors:
        out, err = run_minipy(exe, f"print({s})\n")
        if out or err != msg:
            print(f"DIFFERS {s}: want {msg!r}, minipy {err!r} {out!r}")
            differ += 1
    print(f"seed {seed}: {count} expressions: {tally['value']} values, "
          f"{tally['ZeroDivisionError']} ZeroDivisionError, {tally['ValueError']} ValueError, "
          f"{tally['overflow']} past 64 bits, {tally['negative power']} negative powers; "
          f"{differ} differ, {leaks} runs with objects left alive")
    sys.exit(1 if differ or leaks else 0)


if __name__ == "__main__":
    main()

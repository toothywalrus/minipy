"""Random programs through both compilers, compared as compare-codegen.py
does:

    python3 tests/fuzz-codegen.py ./minipy SEED COUNT
"""
import ast
import collections
import os
import random
import sys
import tempfile

import codegen

exe, seed, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
rng = random.Random(seed)
NAMES = "a b c xs d _x1".split()
BINARY = "+ - * / // % ** << >> & | ^".split()
COMPARE = ["<", "<=", "==", "!=", ">", ">=", "is", "is not", "in", "not in"]


def sep():
    return rng.choice([", ", ",", ",\n   "])


def expr(depth):
    if depth <= 0 or rng.random() < 0.15:
        return rng.choice([rng.choice(NAMES), rng.choice(NAMES), str(rng.randrange(400)), "1.5",
                           "'s'", "'two words'", "None", "True", "False", "()", "[]", "{}"])
    sub = lambda: expr(depth - 1)
    kind = rng.randrange(14)
    if kind < 3:
        return f"({sub()} {rng.choice(BINARY)} {sub()})"
    if kind == 3:
        return f"({rng.choice(['-', '+', '~', 'not '])}{sub()})"
    if kind == 4:
        return "(" + f" {rng.choice(['and', 'or'])} ".join(sub() for _ in range(rng.randint(2, 4))) + ")"
    if kind == 5:
        return "(" + f" {rng.choice(['and', 'or'])} ".join(["not " + sub(), sub(), sub()]) + ")"
    if kind in (6, 7):
        out = sub()
        for _ in range(rng.choice([1, 1, 2, 3])):
            out += f" {rng.choice(COMPARE)} {sub()}"
        return f"({out})"
    if kind == 8:
        return f"({sub()} if {sub()} else {sub()})"
    if kind == 9:
        return f"{rng.choice(['len', 'str', 'repr', 'hash', 'print', 'type'])}({sub()})"
    if kind == 10:
        dot = rng.choice([".", ".", "\n    ."])
        return f"({rng.choice(NAMES)}{dot}{rng.choice(['append', 'pop'])}({sub()}))"
    if kind == 11:
        n = rng.choice([0, 1, 2, 3, 29, 30, 31]) if rng.random() < 0.3 else rng.randint(1, 3)
        items = [sub() if n < 5 else str(i) for i in range(n)]
        return "[" + sep().join(items) + "]" if rng.random() < 0.5 else \
            "(" + sep().join(items) + ("," if n == 1 else "") + ")"
    if kind == 12:
        n = rng.choice([14, 15, 16, 17, 33, 40]) if rng.random() < 0.2 else rng.randint(0, 3)
        return "{" + sep().join(f"{sub() if n < 5 else i}: {sub() if n < 5 else i}"
                                for i in range(n)) + "}"
    return f"{rng.choice(NAMES)}[{sub()}]"


def target():
    return rng.choice(NAMES) if rng.random() < 0.7 else f"{rng.choice(NAMES)}[{expr(1)}]"


def block(depth, loop, indent):
    return "".join(stmt(depth - 1, loop, indent) for _ in range(rng.randint(1, 3)))


def stmt(depth, loop, indent):
    pad = " " * indent
    kind = rng.randrange(12 if depth > 0 else 8)
    if kind < 2:
        return pad + " = ".join(target() for _ in range(rng.choice([1, 1, 1, 2, 3]))) + \
            f" = {expr(2)}\n"
    if kind == 2:
        return f"{pad}{target()} {rng.choice(BINARY)}= {expr(2)}\n"
    if kind < 5:
        return f"{pad}{expr(3)}\n"
    if kind == 5:
        return pad + "del " + ", ".join(target() for _ in range(rng.randint(1, 3))) + "\n"
    if kind == 6:
        return pad + (rng.choice(["break\n", "continue\n"]) if loop else "pass\n")
    if kind == 7:
        return pad + rng.choice(["import gc, sys\n", "gc.collect()\n", "sys.intern('a')\n", "pass\n"])
    if kind < 10:
        out = f"{pad}if {expr(3)}:\n" + block(depth, loop, indent + 4)
        if rng.random() < 0.3:
            out += f"{pad}elif {expr(2)}:\n" + block(depth, loop, indent + 4)
        if rng.random() < 0.5:
            out += f"{pad}else:\n" + block(depth, loop, indent + 4)
        return out
    out = f"{pad}while {expr(3)}:\n" + block(depth, True, indent + 4)
    if rng.random() < 0.3:
        out += f"{pad}else:\n" + block(depth, loop, indent + 4)
    return out


def has_format(source):
    """'text' % (a, b): CPython turns it into a formatted string in the tree,
    before the compiler sees it (optimize_format() in Python/ast_preprocess.c).
    minipy has no such step."""
    return any(isinstance(n, ast.BinOp) and isinstance(n.op, ast.Mod) and
               isinstance(n.right, ast.Tuple) and isinstance(n.left, ast.Constant) and
               isinstance(n.left.value, str) for n in ast.walk(ast.parse(source)))


same = refused = differ = instructions = 0
reasons = collections.Counter()
path = os.path.join(tempfile.mkdtemp(), "p.py")
for _ in range(count):
    source = "x = 0\n" + "".join(stmt(3, False, 0) for _ in range(rng.randint(1, 5)))
    if has_format(source):
        continue
    open(path, "w").write(source)
    mine, error = codegen.minipy(exe, path)
    if mine is None:
        refused += 1
        reasons[error.split("error: ")[-1]] += 1
        continue
    theirs = codegen.cpython(source)
    instructions += len(mine)
    if mine == theirs:
        same += 1
        continue
    differ += 1
    at = next((i for i, (a, b) in enumerate(zip(mine, theirs)) if a != b), min(len(mine), len(theirs)))
    if differ <= 3:
        print(f"DIFFERS at {at}: minipy {mine[at:at + 2]}, CPython {theirs[at:at + 2]}\n{source}")
print(f"seed {seed}: {same} random programs the same ({instructions} instructions), "
      f"{differ} differ, {refused} refused")
if refused:
    print("  refused:", dict(reasons))
sys.exit(differ != 0)

"""Differential test of the parser: random input through minipy and CPython.

    python3 tests/fuzz-ast.py ./minipy [SEED] [COUNT]

Two kinds of input, COUNT of each:

- expressions: random expression trees from the part of Python minipy
  parses, printed with random spacing and redundant parentheses. Both must
  accept them, and `minipy --ast-attrs` must print what CPython's
  ast.dump(tree, indent=2, include_attributes=True) prints.
- soup: random sequences of the tokens those expressions use, mostly not
  valid Python. Whenever either side accepts one, both must accept it with
  the same tree. When both reject one, the script counts how often the
  error is reported at the same line and column, and with the same message.
  A soup CPython accepts and minipy rejects as "not supported" (a starred
  expression, say) is counted apart.

Prints the first few differences and a summary. Not part of `make test`:
needs CPython 3.15 as python3.
"""
import ast
import os
import random
import subprocess
import sys
import tempfile
import warnings

warnings.simplefilter("ignore")     # SyntaxWarning for "\d" and the like

NAMES = ["a", "b", "x", "y1", "_z", "f", "obj"]
NUMBERS = ["0", "7", "42", "3.5", ".5", "1.", "1e9", "2.5E-3", "00", "1e999",
           "123456789012345678901234567890", "0.1", "1e16", "1e-5"]
STRINGS = ["'s'", '"t"', "'it\\'s'", "'\\n'", "'\\x41\\t'", '""', "'\\d'", "'é'"]
BINARY = ["+", "-", "*", "/", "//", "%", "@", "**", "<<", ">>", "&", "|", "^"]
COMPARE = ["<", ">", "<=", ">=", "==", "!=", "in", "not in", "is", "is not"]
UNARY = ["-", "+", "~", "not "]


def expr(rng, depth):
    """A random expression as source text."""
    return _expr(rng, depth)[0]


def _expr(rng, depth):
    """(text, loose): loose if the text is a not-expression, a conditional
    expression or a tuple, which need parentheses inside other operators."""
    def tight(d):
        text, loose = _expr(rng, d)
        return f"({text})" if loose else text

    if depth <= 0 or rng.random() < 0.25:
        k = rng.random()
        if k < 0.4:
            return rng.choice(NAMES), False
        if k < 0.7:
            return rng.choice(NUMBERS), False
        if k < 0.85:
            return " ".join(rng.choice(STRINGS) for _ in range(rng.randint(1, 2))), False
        return rng.choice(["True", "False", "None", "..."]), False
    d = depth - 1
    k = rng.randrange(14)
    if k < 4:
        return f"{tight(d)} {rng.choice(BINARY)} {tight(d)}", False
    if k == 4:
        op = rng.choice(UNARY)
        return f"{op}{tight(d)}", op == "not "
    if k == 5:
        return " ".join([tight(d)] + [f"{rng.choice(COMPARE)} {tight(d)}"
                                      for _ in range(rng.randint(1, 3))]), False
    if k == 6:
        op = rng.choice([" and ", " or "])
        return op.join(tight(d) for _ in range(rng.randint(2, 3))), False
    if k == 7:
        return f"{tight(d)} if {tight(d)} else {_expr(rng, d)[0]}", True
    if k == 8:
        return f"({_expr(rng, d)[0]})", False
    if k == 9:
        items = [tight(d) for _ in range(rng.randint(0, 3))]
        trail = "," if items and rng.random() < 0.3 else ""
        if len(items) == 1 and rng.random() < 0.5:
            trail = ","
        open_, close = rng.choice(["()", "[]", "{}"])
        if open_ == "{" and items and rng.random() < 0.5:
            items = [f"{i}: {tight(d)}" for i in items]
        return open_ + ", ".join(items) + trail + close, False
    if k == 10:
        args = [tight(d) for _ in range(rng.randint(0, 2))]
        args += [f"{rng.choice(NAMES)}={tight(d)}" for _ in range(rng.randint(0, 2))]
        return f"{rng.choice(NAMES)}({', '.join(args)})", False
    if k == 11:
        return f"{rng.choice(NAMES)}.{rng.choice(NAMES)}", False
    if k == 12:
        parts = [rng.choice(["", tight(d)]) for _ in range(rng.randint(2, 3))]
        index = ":".join(parts) if rng.random() < 0.6 else tight(d)
        if rng.random() < 0.2:
            index += ", " + tight(d)
        return f"{rng.choice(NAMES)}[{index}]", False
    return f"{tight(d)}, {tight(d)}", True


SOUP = (NAMES + NUMBERS[:6] + STRINGS[:3] + BINARY + ["<", ">", "==", "!=", "<="] +
        ["not", "in", "is", "and", "or", "if", "else", "True", "None"] +
        ["(", ")", "[", "]", "{", "}", ",", ":", ".", " ", " ", " "])


def soup(rng):
    return "".join(rng.choice(SOUP) + rng.choice(["", " "]) for _ in range(rng.randint(1, 12)))


def cpython(src):
    try:
        tree = ast.parse(src)
    except SyntaxError as e:
        return None, (e.lineno, e.offset, e.msg)
    return ast.dump(tree, indent=2, include_attributes=True) + "\n", None


def minipy(exe, path, src):
    with open(path, "w") as f:
        f.write(src)
    run = subprocess.run([exe, "--ast-attrs", path], capture_output=True, text=True)
    if run.returncode == 0:
        return run.stdout, None
    # FILE:LINE:COL: error: MESSAGE
    _, line, col, rest = run.stderr.strip().split(":", 3)
    return None, (int(line), int(col), rest.removeprefix(" error: "))


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else "./minipy"
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 1000
    rng = random.Random(seed)
    shown = 0
    stats = {"expr same": 0, "expr differ": 0, "soup accepted": 0, "soup differ": 0,
             "unsupported": 0, "both reject": 0, "same place": 0, "same message": 0}
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "snippet.py")
        for kind in ("expr", "soup"):
            for _ in range(count):
                src = (expr(rng, 4) if kind == "expr" else soup(rng)) + "\n"
                c_tree, c_err = cpython(src)
                m_tree, m_err = minipy(exe, path, src)
                if c_tree is None and m_tree is None:
                    stats["both reject"] += 1
                    stats["same place"] += c_err[:2] == m_err[:2]
                    stats["same message"] += c_err == m_err
                    continue
                same = c_tree == m_tree
                if kind == "soup" and m_err and m_err[2].endswith("not supported"):
                    stats["unsupported"] += 1
                    continue
                if kind == "expr":
                    stats["expr same" if same else "expr differ"] += 1
                else:
                    stats["soup accepted"] += 1
                    stats["soup differ"] += not same
                if not same and shown < 5:
                    shown += 1
                    print("DIFFERS", repr(src))
                    print("  cpython:", c_err or "accepted")
                    print("  minipy: ", m_err or "accepted")
    print(f"seed {seed}: {count} expressions, {stats['expr same']} same, "
          f"{stats['expr differ']} differ\n"
          f"  {count} soups: {stats['soup accepted']} accepted by both or by one, "
          f"{stats['soup differ']} differ, {stats['unsupported']} not supported by minipy;\n"
          f"  {stats['both reject']} rejected by both, {stats['same place']} at the same "
          f"place, {stats['same message']} also with the same message")
    return 1 if stats["expr differ"] or stats["soup differ"] else 0


if __name__ == "__main__":
    sys.exit(main())

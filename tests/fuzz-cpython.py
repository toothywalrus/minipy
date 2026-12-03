"""Differential test: random snippets through minipy and through CPython.

    python3 tests/fuzz-cpython.py ./minipy [SEED] [COUNT]

Each snippet is glued together from pieces of the subset minipy tokenizes
(ASCII, "\\n" line endings). Whenever minipy accepts a snippet, its
--tokens output must equal CPython's tokenize output without ENCODING,
COMMENT and NL tokens. Prints the first few differences and a summary.
Not part of `make test`: needs CPython 3.15 as python3.
"""
import difflib
import io
import os
import random
import subprocess
import sys
import tempfile
import tokenize

PIECES = [
    "a", "bc", "_x1", "if", "def", "0", "7", "42", "3.5", ".5", "1.", "1e9",
    "2.5E-3", "1e+2", "00", "0.0", "0e0", "9.e-1", "1if", "1else", "x.y", "1..2",
    "'s'", '"t"', "'it\\'s'", '"\\\\"', "''",
    "+", "-", "*", "**", "/", "//", "%", "@", "<<", ">>", "&", "|", "^", "~",
    ":=", "<", ">", "<=", ">=", "==", "!=", "<>", "->", "...", ".", ",", ":",
    ";", "=", "+=", "-=", "**=", "//=", ">>=", "@=",
    "(", ")", "[", "]", "{", "}",
    " ", " ", "  ", "\t", "# c", "#",
    "\n", "\n", "\n    ", "\n  ", "\n        ", "\n\n", "\n# k\n",
]


def cpython_tokens(src):
    lines = []
    try:
        for t in tokenize.tokenize(io.BytesIO(src.encode()).readline):
            if t.type in (tokenize.ENCODING, tokenize.COMMENT, tokenize.NL):
                continue
            pos = f"{t.start[0]},{t.start[1]}-{t.end[0]},{t.end[1]}:"
            lines.append(f"{pos:<20}{tokenize.tok_name[t.exact_type]:<15}{t.string!r:<15}\n")
    except (SyntaxError, tokenize.TokenError):
        return "<tokenize error>\n"
    return "".join(lines)


def main():
    minipy = sys.argv[1] if len(sys.argv) > 1 else "./minipy"
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 4000
    rng = random.Random(seed)
    accepted = differ = 0
    with tempfile.TemporaryDirectory() as tmp:
        path = os.path.join(tmp, "snippet.py")
        for _ in range(count):
            src = "".join(rng.choice(PIECES) for _ in range(rng.randint(1, 25)))
            if rng.random() < 0.5:
                src += "\n"
            with open(path, "w", newline="") as f:
                f.write(src)
            run = subprocess.run([minipy, "--tokens", path], capture_output=True, text=True)
            if run.returncode != 0:
                continue
            accepted += 1
            expected = cpython_tokens(src)
            if expected != run.stdout:
                differ += 1
                if differ <= 5:
                    print("DIFFERS", repr(src))
                    sys.stdout.writelines(difflib.unified_diff(
                        expected.splitlines(True), run.stdout.splitlines(True),
                        "cpython", "minipy", n=0))
    print(f"seed {seed}: {count} snippets, minipy accepted {accepted}, {differ} differ")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())

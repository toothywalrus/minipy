"""Run every program of tests/run, tests/cycles and examples twice, as
bytecode and by walking the tree, and compare the output, the error, the
exit status and that no object is left:

    python3 tests/compare-walk.py ./minipy

How many objects were made is left out: a constant in a loop is made once
by the compiler, and at every turn by the walker. Programs that differ on
purpose are listed with the reason.
"""
import glob
import re
import subprocess
import sys

EXPECTED = {
    "const-once.py": "the walker makes a constant at every evaluation",
    "err-late-count.py": "the walker counts len()'s arguments before it evaluates them",
}

exe = sys.argv[1] if len(sys.argv) > 1 else "./minipy"
counts = {"same": 0, "expected": 0, "DIFFERS": 0}


def run(mode, path):
    p = subprocess.run([exe, mode, path], capture_output=True, text=True, errors="surrogateescape")
    return p.returncode, p.stdout, re.sub(r": \d+ made, \d+ freed", "", p.stderr)


for path in sorted(glob.glob("tests/run/*.py") + glob.glob("tests/cycles/*.py") +
                   glob.glob("examples/*.py")):
    vm, walk = run("--refs", path), run("--walk-refs", path)
    name = path.split("/")[-1]
    kind = "same" if vm == walk else "expected" if name in EXPECTED else "DIFFERS"
    counts[kind] += 1
    if kind == "DIFFERS":
        print(kind, path, "exit", vm[0], walk[0])
        for a, b in zip(vm[1:], walk[1:]):
            for x, y in zip(a.splitlines() + [None], b.splitlines() + [None]):
                if x != y:
                    print("  bytecode:", x, "\n  walker:  ", y)
                    break
print(f"{counts['same']} same, {counts['expected']} differ on purpose, {counts['DIFFERS']} differ otherwise")
sys.exit(counts["DIFFERS"] != 0)

"""Compile every program of tests/run, tests/cycles and examples with minipy
and with CPython, and compare the instruction lists: opcode, argument and
the four numbers of the source position.

    python3 tests/compare-codegen.py ./minipy
"""
import glob
import sys

import codegen

exe = sys.argv[1] if len(sys.argv) > 1 else "./minipy"
same = refused = differ = count = 0
for path in sorted(glob.glob("tests/run/*.py") + glob.glob("tests/cycles/*.py") +
                   glob.glob("examples/*.py")):
    mine, error = codegen.minipy(exe, path)
    if mine is None:
        refused += 1
        continue
    theirs = codegen.cpython(open(path, "rb").read())
    count += len(mine)
    if mine == theirs:
        same += 1
        continue
    differ += 1
    at = next((i for i, (a, b) in enumerate(zip(mine, theirs)) if a != b), min(len(mine), len(theirs)))
    print(f"DIFFERS {path} at {at}: minipy {mine[at:at + 1]}, CPython {theirs[at:at + 1]}")
print(f"{same} programs the same ({count} instructions), {differ} differ, "
      f"{refused} that minipy does not compile")
sys.exit(differ != 0)

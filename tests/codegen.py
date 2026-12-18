"""minipy's instruction list and CPython's for one program, for
compare-codegen.py and fuzz-codegen.py.

CPython's comes from _testinternalcapi.compiler_codegen(), which runs its
compiler up to the point where the optimizer would start. The module is
for CPython's own tests and is missing from some builds.
"""
import ast
import subprocess
import sys
import warnings

try:
    from _testinternalcapi import compiler_codegen
except ImportError:
    sys.exit("this python3 has no _testinternalcapi, which comes with CPython's tests")

import opcode
PLACEHOLDER = 256       # ANNOTATIONS_PLACEHOLDER, which CPython puts after RESUME


def cpython(source):
    tree = ast.parse(source)
    # CPython stores a leading string as __doc__; minipy has no docstrings.
    first = tree.body[0] if tree.body else None
    if isinstance(first, ast.Expr) and isinstance(getattr(first.value, "value", None), str):
        first.value.value = 0
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")
        seq, _ = compiler_codegen(tree, "x", 0)
    rows = [list(i) for i in seq.get_instructions()]
    at = [i for i, r in enumerate(rows) if r[0] == PLACEHOLDER]
    assert at == [1], at
    for r in rows:
        if r[0] in opcode.hasjrel or r[0] > PLACEHOLDER:
            r[1] -= r[1] > 1
        if r[1] is None:
            r[1] = -1
    del rows[1]
    return rows


def minipy(exe, path):
    """The rows, or None with the error when minipy refuses the program."""
    run = subprocess.run([exe, "--codegen", path], capture_output=True, text=True,
                         errors="surrogateescape")
    if run.returncode:
        return None, run.stderr.strip()
    return [[int(x) for x in line.split()] for line in run.stdout.splitlines()], None

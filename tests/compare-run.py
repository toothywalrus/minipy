"""Run every tests/run/NAME.py with minipy and with CPython, and compare:

    python3 tests/compare-run.py ./minipy

"same" means the same stdout, and either no error from both or the same
exception, message and line. Two parts of CPython's messages are left out
of the comparison: the "SyntaxError: " in front of errors found before the
program runs (minipy's parser and checker do not print it), and the
"Did you mean: ...?" that CPython adds to some NameErrors. Anything else
is a difference. Each program that differs on purpose is listed in
EXPECTED with the reason; the script fails only on a difference that is
not listed there.
"""
import glob
import re
import subprocess
import sys

# Programs whose difference from CPython is intended at this lesson.
EXPECTED = {
    "identity.py": "minipy makes a new int object for every constant and result",
    "invert-bool.py": "CPython also warns, on stderr, that ~ on a bool is deprecated",
    "err-overflow-add.py": "minipy's ints are 64-bit; CPython's grow as needed",
    "err-overflow-mul.py": "minipy's ints are 64-bit; CPython's grow as needed",
    "err-overflow-power.py": "minipy's ints are 64-bit; CPython's grow as needed",
    "err-overflow-shift.py": "minipy's ints are 64-bit; CPython's grow as needed",
    "err-overflow-negate.py": "minipy's ints are 64-bit; CPython's grow as needed",
    "err-overflow-floordiv.py": "minipy's ints are 64-bit; CPython's grow as needed",
    "err-literal.py": "minipy's ints are 64-bit; CPython's grow as needed",
    "err-negative-power.py": "a negative power makes a float, and minipy has no floats",
    "err-true-division.py": "'/' makes a float, and minipy has no floats",
    "err-string.py": "no strings yet",
    "err-def.py": "no functions yet",
    "err-call.py": "no calls yet but print() and type()",
    "err-print-name.py": "functions are not objects yet",
    "err-assign-type.py": "a call names print or type directly, so they cannot be assigned to",
}


def cpython_error(stderr):
    """(line, 'Name: message') from a CPython traceback, or None."""
    if not stderr.strip():
        return None
    lines = [l for l in re.findall(r'line (\d+)', stderr)]
    last = stderr.strip().splitlines()[-1]
    last = re.sub(r"^SyntaxError: ", "", last)
    last = re.sub(r"\. Did you mean: .*\?$", "", last)
    return (int(lines[-1]) if lines else 0, last)


def minipy_error(stderr):
    m = re.match(r'[^:]+:(\d+):\d+: error: (.*)', stderr.strip())
    if not m:
        return None
    return (int(m.group(1)), m.group(2))


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else "./minipy"
    counts = {"same": 0, "expected": 0, "DIFFERS": 0}
    for path in sorted(glob.glob("tests/run/*.py")):
        name = path.split("/")[-1]
        py = subprocess.run(["python3", path], capture_output=True, text=True)
        mp = subprocess.run([exe, path], capture_output=True, text=True)
        same = py.stdout == mp.stdout and cpython_error(py.stderr) == minipy_error(mp.stderr)
        if same:
            kind = "same"
        elif name in EXPECTED:
            kind = "expected"
        else:
            kind = "DIFFERS"
        counts[kind] += 1
        print(f"{kind:9} {path}")
        if kind != "same":
            if py.stdout != mp.stdout:
                print(f"          CPython stdout: {py.stdout.strip()!r}")
                print(f"          minipy stdout:  {mp.stdout.strip()!r}")
            pe, me = cpython_error(py.stderr), minipy_error(mp.stderr)
            if pe != me:
                print(f"          CPython: {pe[1] if pe else 'no error'}")
                print(f"          minipy:  {me[1] if me else 'no error'}")
            if kind == "expected":
                print(f"          ({EXPECTED[name]})")
    print(f"{counts['same']} same, {counts['expected']} differ on purpose, "
          f"{counts['DIFFERS']} differ otherwise")
    sys.exit(1 if counts["DIFFERS"] else 0)


if __name__ == "__main__":
    main()

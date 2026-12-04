"""Compare minipy's syntax trees with CPython's, for every tests/parse/*.py.

    python3 tests/compare-ast.py ./minipy

For a file both accept, `minipy --ast` must print what
ast.dump(ast.parse(source), indent=2) prints, and `minipy --ast-attrs` what
the same call prints with include_attributes=True. For a file either one
rejects, the script prints both errors: minipy's, and the SyntaxError
that ast.parse() raises. Needs python3 on PATH; written against CPython
3.15.2.
"""
import ast
import glob
import subprocess
import sys
import warnings

warnings.simplefilter("ignore")     # SyntaxWarning for "\d" and the like


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else "./minipy"
    print(f"Python {sys.version.split()[0]}")
    differ = 0
    for path in sorted(glob.glob("tests/parse/*.py")):
        source = open(path, "rb").read()
        try:
            tree = ast.parse(source, path)
            cpython_err = None
        except SyntaxError as e:
            cpython_err = f"{path}:{e.lineno}:{e.offset}: {type(e).__name__}: {e.msg}"
        runs = [subprocess.run([exe, mode, path], capture_output=True, text=True)
                for mode in ("--ast", "--ast-attrs")]
        if cpython_err is None and runs[0].returncode == 0:
            same = (runs[0].stdout == ast.dump(tree, indent=2) + "\n" and
                    runs[1].stdout == ast.dump(tree, indent=2, include_attributes=True) + "\n")
            print(f"{'same   ' if same else 'DIFFERS'} {path}")
            differ += not same
            continue
        print(f"error   {path}")
        print(f"        minipy:  {runs[0].stderr.strip() or 'no error'}")
        print(f"        CPython: {cpython_err or 'no error'}")
    return 1 if differ else 0


if __name__ == "__main__":
    sys.exit(main())

"""Rewrite the expected outputs from the current build:

    python3 tests/record-expected.py ./minipy

tests/parse/NAME.ast and NAME.err from `minipy --ast`, and every
tests/traces/NAME.json from `minipy --trace` (NAME.expr.json from
`--trace-expr`, NAME.stmt.json from `--trace-stmt`, NAME.decide.json from
`--trace-decide`) on examples/NAME.py.
A NAME.err left over from an input that no longer fails is reported, not
removed. Review the diff before committing.
"""
import glob
import os
import subprocess
import sys

MODES = {".expr": "--trace-expr", ".stmt": "--trace-stmt", ".decide": "--trace-decide"}


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else "./minipy"
    for path in sorted(glob.glob("tests/parse/*.py")):
        run = subprocess.run([exe, "--ast", path], capture_output=True, text=True)
        base = path[:-3]
        with open(base + ".ast", "w") as f:
            f.write(run.stdout)
        if run.stderr:
            with open(base + ".err", "w") as f:
                f.write(run.stderr)
        elif os.path.exists(base + ".err"):
            print(f"{base}.err: no error any more; remove it")
    for path in sorted(glob.glob("tests/traces/*.json")):
        name, mode = os.path.basename(path)[:-5], "--trace"
        for suffix, m in MODES.items():
            if name.endswith(suffix):
                name, mode = name[:-len(suffix)], m
        run = subprocess.run([exe, mode, f"examples/{name}.py"], capture_output=True, text=True)
        with open(path, "w") as f:
            f.write(run.stdout)


if __name__ == "__main__":
    main()

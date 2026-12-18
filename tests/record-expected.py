"""Rewrite the expected outputs from the current build:

    python3 tests/record-expected.py ./minipy

tests/parse/NAME.ast and NAME.err from `minipy --ast`, tests/run/NAME.out
and NAME.err from running `minipy NAME.py`, tests/asm/NAME.out and NAME.err
from `minipy --asm`, tests/dis/NAME.out from `minipy --dis`, and every
tests/traces/NAME.json from `minipy --trace` (NAME.expr.json from
`--trace-expr`, NAME.stmt.json from `--trace-stmt`, NAME.decide.json from
`--trace-decide`, NAME.eval.json from `--trace-eval`, NAME.heap.json from
`--trace-heap`, NAME.ops.json from `--trace-ops`, NAME.int.json from
`--trace-int`, NAME.str.json from `--trace-str`, NAME.list.json from
`--trace-list`, NAME.dict.json from `--trace-dict`, NAME.names.json from
`--trace-names`, NAME.gc.json from `--trace-gc`, NAME.collect.json from
`--trace-collect`, NAME.gens.json from `--trace-gens`, NAME.pool.json from
`--trace-pool`) on examples/NAME.py; and
tests/cycles/NAME.out and NAME.refs from `minipy --refs NAME.py`, its
stdout and the last line of its stderr.
A NAME.err left over from an input that no longer fails is reported, not
removed. Review the diff before committing.
"""
import glob
import os
import subprocess
import sys

MODES = {".expr": "--trace-expr", ".stmt": "--trace-stmt", ".decide": "--trace-decide",
         ".eval": "--trace-eval", ".heap": "--trace-heap", ".ops": "--trace-ops",
         ".int": "--trace-int", ".str": "--trace-str",
         ".list": "--trace-list", ".dict": "--trace-dict",
         ".names": "--trace-names", ".gc": "--trace-gc", ".collect": "--trace-collect",
         ".gens": "--trace-gens", ".pool": "--trace-pool", ".vm": "--trace-vm",
         ".compile": "--trace-compile"}


def main():
    exe = sys.argv[1] if len(sys.argv) > 1 else "./minipy"
    for path in sorted(glob.glob("tests/parse/*.py")) + sorted(glob.glob("tests/run/*.py")):
        run_mode = path.startswith("tests/run/")
        run = subprocess.run([exe, path] if run_mode else [exe, "--ast", path],
                             capture_output=True)
        base = path[:-3]
        with open(base + (".out" if run_mode else ".ast"), "wb") as f:   # bytes: a str
            f.write(run.stdout)                                           # may print any
        if run.stderr:
            with open(base + ".err", "wb") as f:
                f.write(run.stderr)
        elif os.path.exists(base + ".err"):
            print(f"{base}.err: no error any more; remove it")
    for path in sorted(glob.glob("tests/asm/*.asm")):
        run = subprocess.run([exe, "--asm", path], capture_output=True)
        with open(path[:-4] + ".out", "wb") as f:
            f.write(run.stdout)
        if run.stderr:
            with open(path[:-4] + ".err", "wb") as f:
                f.write(run.stderr)
    for path in sorted(glob.glob("tests/run-asm/*.asm")):
        run = subprocess.run([exe, "--run-asm", path], capture_output=True)
        with open(path[:-4] + ".out", "wb") as f:
            f.write(run.stdout)
        if run.stderr:
            with open(path[:-4] + ".err", "wb") as f:
                f.write(run.stderr)
    for path in sorted(glob.glob("tests/dis/*.py")):
        with open(path[:-3] + ".out", "wb") as f:
            f.write(subprocess.run([exe, "--dis", path], capture_output=True).stdout)
    for path in sorted(glob.glob("tests/cycles/*.py")):
        run = subprocess.run([exe, "--refs", path], capture_output=True)
        with open(path[:-3] + ".out", "wb") as f:
            f.write(run.stdout)
        with open(path[:-3] + ".refs", "wb") as f:
            f.write(run.stderr.splitlines(True)[-1])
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

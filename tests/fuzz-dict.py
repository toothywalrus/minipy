"""Random dict operations through minipy and CPython.

    python3 tests/fuzz-dict.py ./minipy SEED COUNT

Three programs of COUNT random statements on one dict, d, each statement
valid for what d holds at that point: d[k] = v (a new key or an existing
one), del d[k] of a key it holds, d[k] += 1, d[k] read, k in d and
k not in d (for keys it holds and keys it does not), and d replaced by
{} or by a display of 0 to 12 items, repeated keys included. The keys of
the first program are ints, floats, bools, None and tuples, chosen to
collide (multiples of 8, 16 and 32, ints past 2**61, 1 and 1.0 and True);
those of the second are strs; the third mixes both.

Two checks:

1. Contents. Both interpreters print d, and every value read, after every
   statement; the lines must match, and minipy, run with --refs, must end
   with no object alive. CPython runs with PYTHONHASHSEED=0, so its str
   hashes are minipy's.
2. The table, for the first two programs. After every statement CPython
   prints d's index table, slot by slot, and the keys object's log2 size,
   usable and nentries, read from memory with ctypes at the offsets of
   PyDictObject and PyDictKeysObject in Include/cpython/dictobject.h and
   Include/internal/pycore_dict.h (64-bit, default build): ma_keys 32 bytes
   into the dict; dk_log2_size at 8, dk_log2_index_bytes at 9, dk_kind at
   10, dk_usable at 16, dk_nentries at 24 and dk_indices at 32 into the
   keys object. Each read is checked against sys.getsizeof(d), which counts
   the same fields. minipy's --trace-dict draws a frame after each of the
   same statements, with the same fields; they must match, slot for slot.
   The third program is left out of this check: CPython keeps a dict
   whose keys are all strs in a second layout, and rebuilds the table when
   the first other key arrives (insert_combined_dict()), which minipy, with
   one layout, does not.
"""
import json
import os
import random
import re
import subprocess
import sys
import tempfile

TABLE = r'''
import ctypes, sys
_E = sys.getsizeof({})
def _table(d):
    keys = ctypes.c_void_p.from_address(id(d) + 32).value
    log2 = ctypes.c_uint8.from_address(keys + 8).value
    if log2 == 0:
        assert sys.getsizeof(d) == _E
        return "NULL"
    log2b = ctypes.c_uint8.from_address(keys + 9).value
    kind = ctypes.c_uint8.from_address(keys + 10).value
    usable = ctypes.c_ssize_t.from_address(keys + 16).value
    nentries = ctypes.c_ssize_t.from_address(keys + 24).value
    width = 1 << (log2b - log2)
    t = {1: ctypes.c_int8, 2: ctypes.c_int16, 4: ctypes.c_int32, 8: ctypes.c_int64}[width]
    slots = [t.from_address(keys + 32 + i * width).value for i in range(1 << log2)]
    entry = 16 if kind else 24
    assert sys.getsizeof(d) == _E + 32 + (1 << log2b) + ((2 << log2) // 3) * entry
    assert usable + nentries <= (2 << log2) // 3
    return f"{log2} {usable} {nentries} {slots}"
'''


def run(cmd, src, env=None):
    with tempfile.NamedTemporaryFile("w", suffix=".py", delete=False) as f:
        f.write(src)
    try:
        return subprocess.run(cmd + [f.name], capture_output=True, text=True, env=env)
    finally:
        os.unlink(f.name)


NON_STR = (["0", "1", "2", "3", "5", "7", "8", "13", "16", "21", "24", "32", "40", "64", "96",
            "-1", "-2", "-8", "2 ** 61", "2 ** 61 + 8", "2 ** 64", "1.0", "2.5", "-0.5",
            "True", "False", "None", "(1, 2)", "()", "(8,)"] +
           [str(i) for i in range(100, 140)])
STRS = [repr(s) for s in ["a", "b", "c", "ab", "key", "", "x1", "x2", "x3", "π", "naïve"]] + \
       [repr(f"k{i}") for i in range(60)]
VALUES = ["0", "1", "-5", "'v'", "[1]", "(2, 3)", "2.5", "None"]


def ops(rng, count, pool):
    """count statements on d; model holds the keys d has, by value."""
    out, model = [], {}
    for _ in range(count):
        r = rng.random()
        present = list(model)
        if len(model) > 60:
            r = 0.3                     # deletions until it is smaller
        if r < 0.4:
            k = rng.choice(pool)
            out.append(f"d[{k}] = {rng.choice(VALUES)}")
            model[eval(k)] = 0
        elif r < 0.6 and present:
            k = rng.choice([p for p in pool if eval(p) in model])
            out.append(f"del d[{k}]")
            del model[eval(k)]
        elif r < 0.65 and present:
            k = rng.choice([p for p in pool if eval(p) in model])
            out.append(f"d[{k}] = 1")
            out.append(f"d[{k}] += 1")
        elif r < 0.75 and present:
            k = rng.choice([p for p in pool if eval(p) in model])
            out.append(f"print(d[{k}])")
        elif r < 0.85:
            k = rng.choice(pool)
            out.append(f"print({k} in d, {k} not in d)")
        elif r < 0.93:
            n = rng.choice([0, 1, 3, 5, 6, 7, 9, 12])
            items = [(rng.choice(pool), rng.choice(VALUES)) for _ in range(n)]
            out.append("d = {" + ", ".join(f"{k}: {v}" for k, v in items) + "}")
            model = {eval(k): 0 for k, _ in items}
        else:
            out.append("d = {}")
            model = {}
    return out


def table_of(row):
    if "slots" not in row:
        return "NULL"
    k = {f["n"]: f["v"] for f in row["kfields"]}
    slots = [-1 if s["t"] == "" else -2 if s["t"] == "dummy" else int(s["t"]) for s in row["slots"]]
    return f"{k['log2_size']} {k['usable']} {k['nentries']} {slots}"


def check(exe, lines, tables, label):
    differ = 0
    env = dict(os.environ, PYTHONHASHSEED="0")
    # 1. Contents.
    show = "d = {}\n" + "".join(f"{l}\nprint(d)\n" for l in lines)
    want = run(["python3"], show, env)
    got = run([exe, "--refs"], show)
    if want.returncode:
        print(f"{label}: CPython failed:", want.stderr.strip().splitlines()[-1])
        return 1, 0
    if want.stdout != got.stdout:
        w, g = want.stdout.splitlines(), got.stdout.splitlines()
        for x, y in zip(w, g):
            if x != y:
                print(f"{label}: DIFFERS\n  CPython {x}\n  minipy  {y}")
                differ += 1
                break
        if len(w) != len(g):
            print(f"{label}: line counts differ: {got.stderr.strip()[-200:]}")
            differ += 1
    if not re.search(r"\[refs\] 0 objects alive: .*; static objects back to their "
                     r"starting counts\n\Z", got.stderr):
        print(f"{label}: objects left alive:", got.stderr.splitlines()[-1:])
        differ += 1
    if not tables:
        return differ, 0
    # 2. The table after every statement.
    probe = TABLE + "d = {}\n" + "".join(f"{l}\nprint(_table(d))\n" for l in lines)
    want = run(["python3"], probe, env)
    if want.returncode:
        print(f"{label}: CPython's table check failed:", want.stderr.strip()[-300:])
        return differ + 1, 0
    want = want.stdout.splitlines()
    want = [w for w in want if re.match(r"NULL$|\d+ -?\d+ \d+ \[", w)]
    traced = "d = {}\n" + "".join(f"{l}\n" for l in lines)
    frames = json.loads(run([exe, "--trace-dict"], traced).stdout)["frames"][1:]
    have = [table_of(next(r for r in f["rows"] if "d" in r["label"].split(", ")))
            for f in frames]
    resized = 0
    for i, (x, y) in enumerate(zip(want, have)):
        if x != y and differ < 10:
            print(f"{label}: TABLE DIFFERS after {lines[i]}:\n  CPython {x}\n  minipy  {y}")
            differ += 1
        if i and x.split()[0] != want[i - 1].split()[0]:
            resized += 1
    if len(want) != len(have) or len(want) != len(lines):
        print(f"{label}: CPython {len(want)} tables, minipy {len(have)}, {len(lines)} statements")
        differ += 1
    return differ, resized


def main():
    exe, seed, count = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
    rng = random.Random(seed)
    differ, report = 0, []
    for label, pool, tables in (("non-str keys", NON_STR, True), ("str keys", STRS, True),
                                ("mixed keys", NON_STR + STRS, False)):
        lines = ops(rng, count, pool)
        d, resized = check(exe, lines, tables, label)
        differ += d
        report.append(f"{label} {len(lines)} statements" +
                      (f" ({resized} changed the table size)" if tables else ""))
    print(f"seed {seed}: " + "; ".join(report) + f": {differ} differ")
    sys.exit(1 if differ else 0)


if __name__ == "__main__":
    main()

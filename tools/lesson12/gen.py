"""Write a lesson's index.md from lesson.tmpl, filling each @@...@@ marker
from minipy's tree at the lesson's tag, CPython's source tree and the
recorder's transcripts:

    python3 tools/lessonNN/gen.py TREE CPYTHON OUTDIR > index.md

TREE is minipy checked out at the tag (the recorder passes its build
directory), CPYTHON a checkout of CPython at v3.15.2, OUTDIR the recorder's
output. Markers:
    @@file PATH [INDENT]@@         a whole file: ex/ and cpy/ from this
                                   folder, anything else from TREE
    @@minipy PATH A B@@            lines A to B of a file in TREE
    @@cpy PATH A B@@               lines A to B of a file in CPYTHON
    @@rec FILE [INDENT]@@          a transcript, whole
    @@rec FILE I J@@               its commands I to J, with their output
"""
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TREE, CPY, OUT = (os.path.abspath(p) + "/" for p in sys.argv[1:4])


def lines(path, a, b):
    return "".join(open(path).readlines()[a - 1:b])


def ind(s, n):
    return "".join((" " * n + l if l.strip() else l) for l in s.splitlines(True))


def chunks(text):
    return [c for c in re.split(r"(?m)^(?=\$ )", text) if c]


def fill(m):
    parts = m.group(1).split()
    kind, path, nums = parts[0], parts[1], [int(x) for x in parts[2:]]
    if kind == "file":
        base = HERE + "/" if path.startswith(("ex/", "cpy/")) else TREE
        return ind(open(base + path).read(), nums[0] if nums else 0)
    if kind == "minipy":
        return lines(TREE + path, *nums)
    if kind == "cpy":
        return lines(CPY + path, *nums)
    if kind == "rec":
        t = open(OUT + path).read()
        if len(nums) == 2:
            return "".join(chunks(t)[nums[0] - 1:nums[1]])
        return ind(t, nums[0] if nums else 0)
    raise SystemExit("bad marker " + m.group(0))


sys.stdout.write(re.sub(r"@@([^@]+)@@", fill, open(HERE + "/lesson.tmpl").read()))

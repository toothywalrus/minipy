"""Write a lesson's index.md from lesson.tmpl, filling each @@...@@ marker
from minipy's tree at the lesson's tag, CPython's source tree and the
recorder's transcripts:

    python3 tools/lessonNN/gen.py TREE CPYTHON OUTDIR TAG > index.md

TREE is minipy checked out at the tag (the recorder passes its build
directory), CPYTHON a checkout of CPython at v3.15.2, OUTDIR the recorder's
output, TAG the tag the links point at. Markers:
    @@file PATH [INDENT]@@         a whole file: ex/ and cpy/ from this
                                   folder, anything else from TREE
    @@code minipy|cpy PATH A B@@   lines A to B of a file in TREE or CPYTHON
    @@link minipy|cpy PATH A B@@   a link to those lines on GitHub, the text
                                   PATH#LA-LB
A and B are line numbers, or "text" in double quotes: the first line that
contains the text (for B, the first at or after A); B may also be +N, the
line N after A, and a text may end in ~-N or ~+N, the line that many
before or after the one with the text. A code excerpt and its link take
the same arguments, so they cannot point at different lines.
    @@rec FILE [INDENT]@@          a transcript, whole
    @@rec FILE I J [INDENT]@@      its commands I to J, with their output
"""
import os
import re
import shlex
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
TREE, CPY, OUT = (os.path.abspath(p) + "/" for p in sys.argv[1:4])
TAG = sys.argv[4]
ROOT = {"minipy": TREE, "cpy": CPY}
URL = {"minipy": "https://github.com/toothywalrus/minipy/blob/" + TAG + "/",
       "cpy": "https://github.com/python/cpython/blob/v3.15.2/"}


def ind(s, n):
    return "".join((" " * n + l if l.strip() else l) for l in s.splitlines(True))


def chunks(text):
    return [c for c in re.split(r"(?m)^(?=\$ )", text) if c]


def span(src, path, a, b):
    text = open(ROOT[src] + path).read().splitlines(True)

    def find(arg, start):
        if arg.isdigit():
            return int(arg)
        m = re.match(r"(?s)(.*)~([+-]\d+)$", arg)
        if m:
            return find(m.group(1), start) + int(m.group(2))
        for i in range(start - 1, len(text)):
            if arg in text[i]:
                return i + 1
        raise SystemExit("%s: no line with %r" % (path, arg))
    first = find(a, 1)
    last = first + int(b[1:]) if b.startswith("+") else find(b, first)
    if last < first:
        raise SystemExit("%s: %s ends before %s" % (path, b, a))
    return first, last, "".join(text[first - 1:last])


def fill(m):
    parts = shlex.split(m.group(1))
    kind, path, rest = parts[0], parts[1], parts[2:]
    if kind == "file":
        base = HERE + "/" if path.startswith(("ex/", "cpy/", "gcsize.c", "captions.py")) else TREE
        return ind(open(base + path).read(), int(rest[0]) if rest else 0)
    if kind in ("code", "link"):
        src, path, a, b = parts[1], parts[2], parts[3], parts[4]
        first, last, body = span(src, path, a, b)
        if kind == "code":
            return body
        anchor = "#L%d-L%d" % (first, last) if first != last else "#L%d" % first
        return "[%s%s](%s%s%s)" % (path, anchor, URL[src], path, anchor)
    if kind == "rec":
        t = open(OUT + path).read()
        nums = [int(x) for x in rest]
        if len(nums) >= 2:
            return ind("".join(chunks(t)[nums[0] - 1:nums[1]]), nums[2] if len(nums) > 2 else 0)
        return ind(t, nums[0] if nums else 0)
    raise SystemExit("bad marker " + m.group(0))


sys.stdout.write(re.sub(r"@@([^@]+)@@", fill, open(HERE + "/lesson.tmpl").read()))

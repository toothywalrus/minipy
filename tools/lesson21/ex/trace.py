"""The lesson's figure, as JSON for the pyc-vm widget, from minipy's
--trace-compile output on stdin: the instructions written so far, and the
node each one comes from."""
import json
import sys

trace = json.load(sys.stdin)
lines = trace["source"].splitlines()
code, frames, labels = [], [], {}


def name(label):
    """Labels numbered in the order the code meets them, as the text does."""
    return labels.setdefault(label, f"L{len(labels) + 1}")


for step in trace["steps"]:
    line, start, end_line, end = step["pos"]
    frame = {"src": lines[line - 1] if line > 0 else ""}
    if line > 0:
        frame["mark"] = [start, end if end_line == line else len(lines[line - 1])]
    if "label" in step:
        at = step["marks"] - 1          # the figure leaves RESUME out
        while len(code) <= at:
            code.append(["", ""])
        code[at][0] = (code[at][0] + " " + name(step["label"])).strip()
        frame["caption"] = f"{step['node']}: label {name(step['label'])} marks the next instruction."
        frame["new"] = [at]
    else:
        text = step["op"] + (" " + name(step["to"]) if "to" in step else
                             f" {step['text'] or step.get('arg', '')}".rstrip())
        if code and code[-1][1] == "":
            code[-1][1] = text
        else:
            code.append(["", text])
        what = f"{step['node']}: write {text}."
        if "to" in step and not any(name(step["to"]) in row[0].split() for row in code):
            what = f"{step['node']}: write {text}. Where {name(step['to'])} is, is not known yet."
        if step["node"] == "Module":
            what = f"After the last statement: write {text}."
        frame["caption"] = what
        frame["new"] = [len(code) - 1]
    frame["code"] = [list(row) for row in code]
    frames.append(frame)
json.dump({"frames": frames}, sys.stdout)

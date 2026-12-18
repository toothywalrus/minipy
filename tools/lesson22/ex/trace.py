"""The lesson's figure, as JSON for the pyc-vm widget, from minipy's
--trace-vm output on stdin: what each instruction finds."""
import json
import sys

trace = json.load(sys.stdin)
lines = trace["source"].splitlines()
code = trace["code"]
at = {ins["at"]: i for i, ins in enumerate(code)}


def caption(ins, stack):
    top, text = stack[::-1], ins["text"]
    match ins["op"]:
        case "RESUME": return "The program starts. The stack is empty."
        case "LOAD_CONST": return f"Push constant {ins['arg']}, {text}."
        case "LOAD_NAME": return f"Find {text} in the variables, or else among the builtins, and push it."
        case "STORE_NAME": return f"Pop the value and store it in {text}."
        case "BUILD_LIST": return f"Pop {ins['arg']} value, and push a list that holds it."
        case "LOAD_ATTR":
            return "Pop the list. Push its type's append method, and the list on top, as the method's self."
        case "PUSH_NULL": return "len and print are plain functions: NULL stands where a self would be."
        case "CALL":
            n = ins["arg"]
            who = stack[-2 - n].strip("<>").replace("built-in function ", "").replace(
                " of 'list' objects", "")
            own = "" if stack[-1 - n] == "NULL" else " and the self under it"
            return f"Call {who} with the top value{own}. All of them are popped, and the result pushed."
        case "POP_TOP": return f"Pop {top[0]}: the statement's value is not used."
        case "BINARY_OP": return f"Pop {top[0]}, pop {top[1]}, push {top[1]} {text} {top[0]}."
        case "RETURN_VALUE": return "Pop None and leave the loop."
    raise NotImplementedError(ins["op"])


frames = []
for step in trace["steps"]:
    i = at[step["at"]]
    ins = code[i]
    line, start, end_line, end = ins["pos"]
    frame = {"caption": caption(ins, step["stack"]), "pc": i,
             "stack": [s.replace("built-in function ", "").replace(" of 'list' objects", "")
                       for s in step["stack"]], "vars": step["vars"], "src": ""}
    if line > 0 and ins["op"] != "RESUME":
        frame["src"], frame["mark"] = lines[line - 1], [start, end]
    frames.append(frame)
rows = [[str(c["at"]), f"{c['op']} {c['text'].split(' + ')[0] or c.get('arg', '')}".strip()] for c in code]
json.dump({"code": rows, "frames": frames}, sys.stdout)

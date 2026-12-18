"""The lesson's figure: what each instruction of PROGRAM.py finds on the
stack, from a run of stackmachine.py, as JSON for the pyc-vm widget.

    python3 ex/trace.py ex/squares.py
"""
import dis
import json
import sys

import stackmachine

path = sys.argv[1]
source = open(path).read()
code = compile(source, path, "exec")
program = list(dis.get_instructions(code))
at = {ins.offset: i for i, ins in enumerate(program)}
lines = source.splitlines()
frames = []


def text(ins):
    if ins.jump_target is not None:
        return f"{ins.opname} {ins.jump_target}"
    return f"{ins.opname} {ins.argrepr or ('' if ins.arg is None else ins.arg)}".strip()


def show(value, null):
    return "NULL" if value is None and null else getattr(value, "__qualname__", None) or repr(value)


def caption(ins, stack):
    """What the instruction is about to do, in words."""
    top = [show(v, False) for v in stack[-2:]]
    match ins.opname:
        case "RESUME": return "Nothing to do: RESUME marks the start of a code object."
        case "LOAD_SMALL_INT": return f"Push the int {ins.argval}."
        case "LOAD_COMMON_CONSTANT": return f"Push {ins.argval}."
        case "LOAD_NAME": return f"Look up {ins.argval} and push its value."
        case "STORE_NAME": return f"Pop {top[-1]} and store it in {ins.argval}."
        case "BINARY_OP": return f"Pop {top[1]}, pop {top[0]}, push {top[0]} {ins.argrepr} {top[1]}."
        case "COMPARE_OP":
            return f"Pop {top[1]}, pop {top[0]}, push {top[0]} {dis.cmp_op[ins.arg >> 5]} {top[1]}."
        case "POP_JUMP_IF_FALSE":
            return f"Pop {top[-1]}: " + (f"jump to {ins.jump_target}." if not stack[-1] else "no jump.")
        case "NOT_TAKEN": return "Nothing to do: it marks the way taken when the jump before was not."
        case "JUMP_BACKWARD": return f"Go back to {ins.jump_target}."
        case "PUSH_NULL": return "Push NULL, where a method call would have its object."
        case "CALL": return f"Pop {ins.arg} argument, the NULL and the function; push what the call returns."
        case "POP_TOP": return "Pop the call's result: nothing uses it."
        case "RETURN_VALUE": return f"Pop {top[-1]} and return it. The program is over."
    raise NotImplementedError(ins.opname)


def watch(ins, stack, names):
    p = ins.positions
    frame = {"caption": caption(ins, stack), "pc": at[ins.offset],
             "stack": [show(v, i == 1) for i, v in enumerate(stack)],
             "vars": [[n, repr(v)] for n, v in names.items()], "src": ""}
    if p.lineno and ins.opname != "RESUME":
        frame["src"] = lines[p.lineno - 1]
        frame["mark"] = [p.col_offset, p.end_col_offset]
    frames.append(frame)


sys.stdout, out = sys.stderr, sys.stdout        # the program's print() is not the trace
stackmachine.run(code, watch)
json.dump({"code": [[str(i.offset), text(i)] for i in program], "frames": frames}, out)

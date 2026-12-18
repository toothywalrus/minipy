"""Run a program's CPython bytecode, with a list for the value stack.

    python3 stackmachine.py PROGRAM.py
"""
import builtins
import dis
import operator
import sys

BINARY = {"+": operator.add, "-": operator.sub, "*": operator.mul, "%": operator.mod,
          "//": operator.floordiv, "+=": operator.iadd, "-=": operator.isub}
COMPARE = {"<": operator.lt, ">": operator.gt, "==": operator.eq}


def run(code, watch=lambda *args: None):
    program = list(dis.get_instructions(code))
    index = {ins.offset: i for i, ins in enumerate(program)}
    stack, names, at = [], {}, 0
    while True:
        ins = program[at]
        watch(ins, stack, names)
        at += 1
        match ins.opname:
            case "LOAD_SMALL_INT" | "LOAD_CONST" | "LOAD_COMMON_CONSTANT":
                stack.append(ins.argval)
            case "LOAD_NAME":
                name = ins.argval
                stack.append(names[name] if name in names else getattr(builtins, name))
            case "STORE_NAME":
                names[ins.argval] = stack.pop()
            case "BINARY_OP":
                right, left = stack.pop(), stack.pop()
                stack.append(BINARY[ins.argrepr](left, right))
            case "COMPARE_OP":
                right, left = stack.pop(), stack.pop()
                stack.append(COMPARE[dis.cmp_op[ins.arg >> 5]](left, right))
            case "POP_JUMP_IF_FALSE":
                if not stack.pop():
                    at = index[ins.jump_target]
            case "JUMP_BACKWARD" | "JUMP_FORWARD":
                at = index[ins.jump_target]
            case "PUSH_NULL":
                stack.append(None)
            case "CALL":
                args = [stack.pop() for _ in range(ins.arg)][::-1]
                stack.pop()             # the NULL
                stack.append(stack.pop()(*args))
            case "POP_TOP":
                stack.pop()
            case "RETURN_VALUE":
                return stack.pop()
            case "RESUME" | "NOT_TAKEN" | "NOP":
                pass
            case other:
                raise NotImplementedError(other)


if __name__ == "__main__":
    run(compile(open(sys.argv[1]).read(), sys.argv[1], "exec"))

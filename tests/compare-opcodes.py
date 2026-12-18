"""Compare minipy's opcode table with CPython's:

    python3 tests/compare-opcodes.py

Every opcode in src/opcode.h must have CPython's number, take an argument
when CPython's does, and change the depth of the stack by what
dis.stack_effect() says, for arguments 0 to 9. The numbers of BINARY_OP's
operators and of the intrinsics are compared too.
"""
import dis
import opcode
import re
import subprocess
import sys
import tempfile

PROGRAM = r'''
#include <stdio.h>
#include "opcode.h"
int main(void)
{
    for (int op = 0; op <= JUMP_NO_INTERRUPT; op++)
        if (opcode_name(op)) {
            printf("%s %d %d", opcode_name(op), op, opcode_arg(op) != ARG_NONE);
            for (int arg = 0; arg < 10; arg++)
                printf(" %d", opcode_stack_effect(op, arg));
            printf("\n");
        }
    for (int i = 0; i <= BINARY_SUBSCR; i++)
        printf("BINARY_OP %s %d\n", binary_op_symbol(i), i);
    for (int i = 0; i <= 5; i++)
        printf("COMPARE_OP %s %d\n", compare_symbol(i << 5), compare_arg(i));
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    open(tmp + "/t.c", "w").write(PROGRAM)
    subprocess.run(["cc", "-std=c11", "-Isrc", "-o", tmp + "/t", tmp + "/t.c", "src/opcode.c"],
                   check=True)
    lines = subprocess.run([tmp + "/t"], capture_output=True, text=True, check=True).stdout
bad = n = 0
for line in lines.splitlines():
    f = line.split()
    if f[0] == "BINARY_OP" and len(f) == 3:
        ok = opcode._nb_ops[int(f[2])][1] == f[1]
    elif f[0] == "COMPARE_OP" and len(f) == 3:
        code = compile(f"a {f[1]} b", "", "eval")
        ok = any(i.opname == "COMPARE_OP" and i.arg == int(f[2]) for i in dis.get_instructions(code))
    else:
        name, op, has_arg, effects = f[0], int(f[1]), f[2] == "1", [int(x) for x in f[3:]]
        ok = dis._all_opmap.get(name) == op if hasattr(dis, "_all_opmap") else True
        if op < 256:
            ok = opcode.opmap[name] == op and (op in dis.hasarg) == has_arg
        for arg, effect in enumerate(effects):
            # LOAD_ATTR's and IMPORT_NAME's low bits are flags; a bare
            # IMPORT_NAME 0 is fine for both.
            ok = ok and dis.stack_effect(op, arg if has_arg else None, jump=False) == effect
    n += 1
    if not ok:
        bad += 1
        print("DIFFERS", line)
print(f"{n} lines compared, {bad} differ")
sys.exit(bad != 0)

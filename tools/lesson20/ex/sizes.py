"""How big a program is as a tree and as bytecode."""
import ast
import sys

source = open(sys.argv[1]).read()
nodes = [n for n in ast.walk(ast.parse(source)) if isinstance(n, (ast.expr, ast.stmt))]
code = compile(source, sys.argv[1], "exec")
print(len(nodes), "tree nodes;", len(code.co_code), "bytes of bytecode")

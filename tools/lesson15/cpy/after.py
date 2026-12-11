# Runs a program with the collector switched off, deletes its variables,
# as minipy does at the end, and prints how many unreachable objects
# gc.collect() then finds.
import gc, sys
gc.disable()
ns = {}
exec(compile(open(sys.argv[1]).read(), sys.argv[1], "exec"), ns)
ns.clear()
print("gc.collect():", gc.collect())

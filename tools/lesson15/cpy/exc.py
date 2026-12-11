# A cycle in ordinary code: an exception kept in a local variable refers
# to its traceback, the traceback to the function's frame, and the frame
# to its locals, the exception among them.
import gc
gc.disable()

def keeps():
    items = [1025, 1026]
    try:
        1 / 0
    except ZeroDivisionError as e:
        err = e
    return len(items)

def drops():
    items = [1025, 1026]
    try:
        1 / 0
    except ZeroDivisionError as e:
        pass
    return len(items)

gc.set_debug(gc.DEBUG_SAVEALL)
keeps()
print("keeps:", gc.collect(), sorted(type(o).__name__ for o in gc.garbage))
gc.set_debug(0)
gc.garbage.clear()
gc.collect()
drops()
print("drops:", gc.collect())

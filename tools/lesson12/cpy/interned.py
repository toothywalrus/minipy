# The key a STORE_NAME puts in the dict is the str object in the code
# object's co_names, which CPython interns when it makes the code object.
import sys
code = compile("price = 20\nprint(price)\n", "<example>", "exec")
ns = {}
exec(code, ns)
key = next(k for k in ns if k == "price")
print(code.co_names, key is code.co_names[0], sys._is_interned(key))

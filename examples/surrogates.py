# print() of a str with lone surrogates writes bytes that are not UTF-8;
# the trace keeps them as \udcXX escapes, so that it stays valid JSON.
s = "ab\udc80\udcff"
print("x", s, "y")

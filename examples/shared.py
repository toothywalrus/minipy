# Objects made once and shared: two sums that come to a small int give
# the same immortal object, two that come to 1025 give two ints; two equal
# constants made of letters are one interned str.
n = 1000
a = n + 24
b = n + 24
c = n + 25
d = n + 25
s = "spam"
t = "spam"
print(a is b, c is d, s is t)

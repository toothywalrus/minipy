# A million lists, each freed by its count as soon as the next one is
# made: --gc-stats counts the collections they start.
n = 0
while n < 1000000:
    x = [n]
    n = n + 1

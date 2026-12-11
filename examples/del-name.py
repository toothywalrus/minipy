# A name deleted while another still refers to one of its items.
xs = [300, 400]
x = xs[0]
del xs
print(x)

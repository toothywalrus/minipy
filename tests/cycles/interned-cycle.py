# A cycle that holds interned strs: the immortal str of the name x and the
# mortal constant "spam". The collection at the end frees the cycle, and
# the list gives back its references to both: the immortal one must still
# be there, so the names' strs are freed only after that collection.
x = "x"
y = "spam"
xs = [x, y]
xs.append(xs)
del x, y, xs
print("done")

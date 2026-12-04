# bool has its own &, | and ^; everything else comes from int.
print(True & False, True | False, True ^ True)
print(True + True, True * 10, 5 & True, True & 5)
print(-True, +True, True // True, True << 3)
print(1 < 2 < 3, 3 < 2 < 1, 1 == True, None == None, None != 0)
print(NotImplemented, type(NotImplemented))

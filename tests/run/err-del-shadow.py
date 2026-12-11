# A variable named after a type hides it; deleting the variable shows it again.
int = 5
print(int + 1)
del int
print(int, type(7) is int)
del int

# The arguments are evaluated before the function sees how many they are.
print(len([print("first")], print("second")))

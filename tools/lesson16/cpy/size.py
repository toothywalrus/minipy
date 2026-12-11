# sys.getsizeof() adds the size of the PyGC_Head in front of an object
# whose type the collector tracks: the difference is its size.
import sys
print(sys.getsizeof([]) - [].__sizeof__(), sys.getsizeof({}) - {}.__sizeof__())
print(sys.getsizeof(1025) - (1025).__sizeof__())

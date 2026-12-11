# Prints the last frame of a --trace-pool trace, read from stdin: each pool
# in use and its blocks.
import json
import sys

frame = json.load(sys.stdin)["frames"][-1]
for block in frame["blocks"][1:]:
    print(block["label"])
    print("  " + "; ".join(cell["t"] for cell in block["row"]))

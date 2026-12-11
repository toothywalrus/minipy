# Reads a --trace-names trace on stdin and prints the globals dict's slots
# after each statement, as names_table.py prints CPython's.
import json, sys
for f in json.load(sys.stdin)["frames"]:
    row = f["rows"][0]
    print(f["caption"].split(":")[0].ljust(28), " ".join(s["t"] or "." for s in row["slots"]))

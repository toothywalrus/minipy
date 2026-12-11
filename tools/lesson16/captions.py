# Prints the captions of a step-through trace, numbered, that contain the
# given text: python3 captions.py TEXT < trace.json
import json, sys
for i, f in enumerate(json.load(sys.stdin)["frames"], 1):
    if sys.argv[1] in f["caption"]:
        print(i, f["caption"].rstrip())

#!/usr/bin/env python3
"""Compare the fuse maps of two JEDEC files: jedcmp.py a.jed b.jed"""
import re
import sys


def fuses(path):
    text = open(path, "rb").read().decode("latin-1")
    text = text.split("\x02", 1)[-1].split("\x03", 1)[0]
    qf, dflt, f = None, 0, {}
    for field in text.split("*")[1:]:
        field = field.strip()
        if field.startswith("QF"):
            qf = int(field[2:])
        elif field.startswith("F") and field[1:].strip().isdigit():
            dflt = int(field[1:])
        elif field.startswith("L"):
            addr, bits = field[1:].split(None, 1)
            for i, b in enumerate(re.sub(r"\s", "", bits)):
                f[int(addr) + i] = int(b)
    return [f.get(i, dflt) for i in range(qf)]


a, b = fuses(sys.argv[1]), fuses(sys.argv[2])
if len(a) != len(b):
    print("different fuse count: %d vs %d" % (len(a), len(b)))
    sys.exit(1)
diff = [i for i in range(len(a)) if a[i] != b[i]]
for i in diff[:40]:
    print("fuse %5d: %d vs %d" % (i, a[i], b[i]))
print("%d differing fuses" % len(diff))
sys.exit(1 if diff else 0)

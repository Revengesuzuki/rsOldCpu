#!/usr/bin/env python3
"""verdict.py RESULTS_DIR [--list]: count one verdict per file from run.sh output."""
import collections, glob, os, re, sys

ORDER = ["nothing newer", "alarm: start-up path", "alarm: file never asks the CPU",
         "undecided: CPU info kept in an object", "undecided: other", "undecided: exported only",
         "checked", "no caller found"]
NAMED = re.compile(r"avx|sse4|_v[234]\b|shani|aesni|clmul|bmi", re.I)


def verdict(user, heap, n):
    start, export, pointer, checked, only_exported = n[:5]
    if not any(n):
        return ORDER[0]
    if start:
        return ORDER[1]
    if (export or pointer or only_exported) and not user:
        return ORDER[2]
    if export or pointer:
        return ORDER[3] if heap else ORDER[4]
    if only_exported:
        return ORDER[5]
    return ORDER[6] if checked else ORDER[7]


files = []
for path in sorted(glob.glob(os.path.join(sys.argv[1], "out_*.txt"))):
    package = os.path.basename(path)[4:-4]
    for line in open(path, errors="replace"):
        head = re.match(r"== (.+) user=(\d) heap=(\d+) ", line)
        if head:
            files.append((package + "/" + head[1], int(head[2]), int(head[3]), [0] * 7))
        elif files and re.match(r"   [A-Z][\w./]+ +\d", line):
            for i, v in enumerate(line.split()[1:8]):
                files[-1][3][i] += int(v)

groups = collections.defaultdict(list)
for name, user, heap, n in files:
    groups[verdict(user, heap, n)].append(name)
for k in ORDER:
    named = sum(bool(NAMED.search(x.split("/")[-1])) for x in groups[k])
    print(f"{len(groups[k]):5}  {k}" + (f"  ({named} named after a CPU level)" if named else ""))
    if "--list" in sys.argv and k != ORDER[0]:
        for x in groups[k]:
            print("         " + x)
print(f"{len(files):5}  files")

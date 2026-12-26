#!/usr/bin/env python3
"""verdict.py RESULTS_DIR [--list]: count one verdict per file from run.sh output."""
import collections, glob, os, re, sys

ORDER = ["nothing newer", "alarm: start-up path", "alarm: file never asks the CPU",
         "alarm: open path in a file that asks", "undecided: CPU info kept in an object", "undecided: other",
         "undecided: exported only", "undecided: checks at start-up and stops with a message", "checked", "no caller found"]
# the loader of such a file picks it after its own check
NAMED = re.compile(r"avx|sse4|ssse3|_v[234]\b|shani|aesni|clmul|bmi|haswell|skylake|sandybridge|ivybridge|icelake|"
                   r"alderlake|cannonlake|cascadelake|cooperlake|sapphire|nehalem|zen\d|piledriver", re.I)


def verdict(user, heap, refuses, rows):
    # RDRAND and RDSEED always have a fallback next to them, so they never raise an alarm
    n = [sum(r[i] for name, r in rows if name != "RDRAND") for i in range(9)]
    start, export, pointer, checked, only_exported, _, _, is_open, by_name = n
    if not any(n):
        return ORDER[0]
    if refuses and (start or export or pointer):
        return ORDER[7]
    # The standard library checks before its own vector code. A few unchecked uses of the same instruction set are
    # then more likely checks that the trial lost.
    clear = [r for name, r in rows if name != "RDRAND" and 2 * (r[0] + r[1] + r[2]) > r[3]]
    if not user and any(r[0] for r in clear):
        return ORDER[1]
    if not user and any(r[1] or r[2] for r in clear):
        return ORDER[2]
    if is_open:
        return ORDER[3]
    if start or export or pointer:
        return ORDER[4] if heap else ORDER[5]
    if only_exported or by_name:
        return ORDER[6]
    return ORDER[8] if checked else ORDER[9]


groups = collections.defaultdict(list)
total = 0
for path in glob.glob(os.path.join(sys.argv[1], "out_*.txt")):
    name, head, rows = "", None, []
    for line in open(path, errors="replace"):
        if line.startswith("@@ "):
            name = line[3:].strip()
        head = head or re.match(r"== .+ user=(\d) heap=(\d+) refuse=(\d) ", line)
        if re.match(r"   [A-Z][\w./]+ +\d", line):
            rows.append((line.split()[0], [int(v) for v in line.split()[1:10]]))
    if head:
        total += 1
        groups[verdict(int(head[1]), int(head[2]), int(head[3]), rows)].append(name)

for k in ORDER:
    named = sum(bool(NAMED.search(x)) for x in groups[k])
    packages = len({x.split("/")[0] for x in groups[k] if not NAMED.search(x)})
    print(f"{len(groups[k]):5}  {k}" + (f"  ({named} named after a CPU level, the rest from {packages} packages)"
                                        if k.startswith("alarm") else ""))
    if "--list" in sys.argv and k != ORDER[0]:
        for x in sorted(groups[k]):
            print("         " + ("[named] " if NAMED.search(x) else "") + x)
print(f"{total:5}  files")

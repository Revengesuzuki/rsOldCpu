# Rules

These are the rules of the frozen trial that [PLAN.md](../PLAN.md) measures. The program must give the same results. A change to a rule needs a new measurement on files that were not used to find the change.

Each use of a newer instruction gets a level:

| Level | Meaning |
|---|---|
| L4 | reached from start-up, no check on the way |
| L3 | reached from an exported function, no check on the way |
| L2 | reached through a pointer |
| L1 | behind a CPU check |
| L-1 | only exported |
| L-3 | only exported, and the name says which CPU it is for |
| L-2 | only in a table nothing reads |
| L0 | no caller found |

| Result | Levels |
|---|---|
| no check found | L4, L3 and L2 as rules 12 and 13 say |
| undecided | the other uses at L4, L3 and L2, and L-1 and L-3 |
| check found | L1 |
| no caller found | L0 and L-2 |

## Rules

1. Function limits come from `.pdata`, with chained entries merged into their parent. Exports, call targets, relocated pointers and TLS callbacks add the rest.
2. Jump tables end at the bound of the compare in front of them or at the next table. Reading past the end pulled AVX code into plain paths.
3. Start-up roots are the entry point, TLS callbacks, `_initterm` arrays whose first slot is zero, MinGW constructor lists and Python or Node init exports.
   An export is no start when its name says AVX2, SSE4, POPCNT, `Hw` or similar, because its caller has to check. The same goes for exports that only jump to newer code and for exported lambdas and templates of the standard library.
   A call that never comes back ends its block. Without this the code after `_invoke_watson` looked like an unchecked way into the checked branch.
   Where two readings of the same bytes disagree, or a block contains instructions such as ENTER or CLI, it is data and its instructions do not count.
4. CPUID and XGETBV results are followed through registers, stack slots, globals, output pointers, arguments and return values. Multiply and divide stop them. Loads through a tainted address are not tainted.
   The stack cookie check of MSVC keeps the return value. Constants written behind a CPUID test, such as `features |= 4`, count as CPU information inside the function that runs CPUID. The stack is followed through `__chkstk` and stack alignment.
   Imported functions count by name (`cpu_has_x`, `GetChosenTarget`). Bits or a small level that come from another module and guard newer code make the file one that asks about the CPU.
5. A block is checked when some set of answers to the CPU tests keeps it from running.
6. A conditional jump on a CPU flag that leaves the function counts as a check for its target.
7. A compare with a variable nothing in the file writes is decided from its initial value. An address taken up to 15 bytes in front of it spoils this, unless another variable is written in between. A spoiled compare of a zero switch with zero still counts as a check.
   A switch that is only ever set behind a check counts as CPU information.
8. Pointer tables take the level of the code that reads them. A table picked with a CPU value counts as checked.
9. An exported function that the file also uses itself takes its level from that use.
10. `IsProcessorFeaturePresent(23)` is about fast fail, not instructions, and is ignored.
11. TZCNT is ignored because old CPUs run it as BSF.
12. A file that never asks about the CPU raises an alarm for L4, L3 and L2, unless it has at least twice as many checked uses of the same instruction set. Those checks belong to the standard library, and a lone use next to them is more likely a check the analysis lost. L-1 raises no alarm.
13. A file that asks raises an alarm only for an open path from start-up: direct calls with no branch on the way that might be a feature test, or two such call steps right above the function. Callers that contain newer code themselves do not count as a step. Bit tests, switches, small values compared for equality, small results of calls and compares with a stored level might be feature tests. Pointer checks, loop bounds and results of Windows functions are not. Functions with AVX-512 are left out, nobody uses it as the lowest level.
14. Files whose path names a CPU level (`avx2`, `haswell`, `_v3`) are counted apart, because their loader does the check.
15. RDRAND and RDSEED never raise an alarm, a fallback stands next to them. `pow()` of the Microsoft runtime is a note: it runs one AVX move without a check, only for a signalling NaN.
16. A file that says it stops on an old CPU is undecided.
17. All other unchecked uses are undecided.
18. BMI1 and BMI2 count as one set in rule 12, as they did in the measurement.

## Branches named for undecided results

An undecided result with a path names up to two branches, the nearest first and one for each function on the path. A branch is named when it might be a feature test as rule 13 describes and one of its outcomes keeps the newer code, or the call that leads there, from running. If no single branch decides, the nearest of those that decide together is named. A step of the path with a call that no such branch guards is passed over.

This is a hint and changes no result. The real check may be somewhere else, for example where a pointer table is chosen.

## Rules tried and dropped

| Rule | Why it went |
|---|---|
| Checked if one edge of a CPU branch dominates the block | Missed chains of tests and shared function ends |
| Anything loaded through a CPU-derived pointer is CPU information | 9,942 "checked" functions in one file, a confirmed problem disappeared |
| 128 bytes behind every output pointer hold CPU flags | Same leak |
| Match heap fields by offset (`FIELD=1`) | 3 more files settled, 555 functions with a CPU branch became 5,036 in one file |
| Every array of code pointers passed with its end is an initialiser list | Took ordinary function tables for start-up code |
| Every code pointer list after -1 is a constructor list | Same. The list must also end with 0 and be followed by another -1 |
| Every exported function is an entry point | Libraries that export everything looked unchecked |
| Alarm for exported or pointer paths in files that do ask about the CPU | 4 of the 14 files read in the first round were false |
| Alarm for every start-up path | Both false alarms of this kind were in files that ask about the CPU |
| Alarm for one free call step instead of two | 6 files, right and wrong ones mixed |
| Alarm when the file never tests the CPUID bit for that instruction set | The bits get lost when CPUID results pass through a pointer, so a file that checks well looked as if it did not |
| Alarm for an open path from an export | Whoever calls an export may have checked first. All five wrong alarms that files with CPUID raised in the practice sets were of this kind. |
| No alarm when the file checks the same instruction set five times as often | Removed 7 of 37 wrong alarms and 7 right ones. A milder form is kept for files that never ask. |
| Any message about a CPU and an instruction set means the program stops politely | Hid 7 right alarms. Only the .NET message is kept. |

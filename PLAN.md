# rsOldCpu plan

Written 25 December 2026, updated the same day after a second trial. Status: no release code yet. The start of the first version waits for the isa-check comparison.

rsOldCpu answers one question about a Windows release: will this build still start on the oldest processor you promise? It lists newer CPU instructions per function, looks for a CPU check in front of them, and compares the result with the previous release.

## Is it worth building?

Yes, if it is built around the CPU check. Listing instructions is already covered by other tools.

| Tool | What it does | What it leaves open |
|---|---|---|
| isa-check 0.2.0 (alpha, first PyPI release 23 Dec 2026) | Windows files, blame by symbol, CPU baselines, old/new comparison, exit code 1 | No control-flow analysis. It excuses only known runtime-library names. No AMD targets, no published false-alarm figures. |
| cpu-flag-binscan | Linux files, compares with the host or an exported CPU | No Windows files. Skips the AVX family by default. |
| bin-cpuflags-x86 | Lists features and instructions in one file | No CPU comparison, release comparison or check detection described. |
| wheel-isa-check | Linux Python wheels, CI gate, published accuracy | Skips Windows files. Judges the whole file. |

These rows come from READMEs and, for isa-check, its source. None of the tools has been run here yet. Running isa-check on the same files is the first task below, and it can still end the project.

## What the trial showed

A throwaway C++ program (Zydis for decoding) followed calls from the entry point and static initialisers, tracked CPUID results, and marked code that only runs behind such a check. Baseline: x86-64 plus SSE3 and CMPXCHG16B. Test files are x64 EXE, DLL, PYD and NODE files from public Python, npm and NuGet packages. Files over 60 MB were left out.

The first round used 489 files. It left 64 files undecided and 14 with unchecked exported functions. The second round changed the rules on those files, froze them, and then measured twice on packages that had not been opened before.

| Result per file | Development set | Blind set 1 | Blind set 2 |
|---|---|---|---|
| Files | 489 | 740 | 754 |
| Contain newer instructions | 155 | 195 | 176 |
| Alarm: newer code on a start-up path, no check | 2 | 1 | 6 |
| Alarm: newer code, and the file never asks about the CPU | 14 | 21 | 8 |
| Undecided | 39 | 46 | 49 |
| Every use behind a check | 76 | 125 | 111 |
| No caller found | 24 | 2 | 2 |

### Accuracy on the blind sets

- 36 alarms. Each file was compared with a second disassembler's list of CPUID and newer instructions, and the code of the doubtful ones was read. 31 are right: newer code runs with no check in that file. 5 are false or could not be confirmed, so 14% counted as false.
- 18 of the 31 are modules whose file name already says AVX2, SHA or similar. Another program picks them after its own check. Without them the count is 13 right and 5 wrong, or 28%. That misses the target of 1 in 10.
- 4 of the 31 contain only LZCNT. Old CPUs do not crash on it, they compute a different number.
- 30 random "checked" results were read. 28 showed a CPU flag test, 2 could not be settled by reading. 10 of the 30 come from near-identical builds of one package, so this sample is weaker than it looks.
- None of the 24 modules named after a CPU level was called checked: 18 raised an alarm, 6 stayed undecided.
- After set 1, three causes of false alarms were fixed before set 2 was run. The set 1 column shows the result before those fixes. In set 2 the trial crashed on two files, which also stopped the rest of those two packages. The crash was fixed without touching the rules and the skipped files were run afterwards.

One package ships the same version twice, a normal build and an old-CPU build. The normal build still has 10 AVX functions on start-up paths, the old-CPU build has 0.

### Why files stay undecided

Development set, 39 files:

| Cause | Files |
|---|---|
| CPU information is stored in an object on the heap and read back through a pointer | 24 |
| The choice goes through a table or a value the trial cannot follow | 14 |
| The function is only exported, so the caller has to check | 1 |

First round: 78 files (64 through pointers, 14 exported). What moved them:

- Pointer tables are followed from the code that reads them.
- CPU flags are tracked through function arguments, output pointers and pointer variables.
- A block counts as checked when some answer to the CPU tests keeps it from running. This replaced a simpler rule based on dominating branches.
- A file with no CPUID beyond the compiler runtime's own start-up code is reported as never asking.

Matching heap fields by offset was tried and dropped. It settled 3 more files and marked thousands of unrelated branches as CPU checks.

An early version of the new tracking marked 9,942 functions in one file as containing a CPU check, and a confirmed case disappeared from the list. The narrow version marks 47. The number of marked functions has to be a regression test.

### The 14 files with exported functions

The call path of each was traced, and the code in front was read for six of them. 3 never ask about the CPU, so they are alarms now. 4 have a check and are cleared. 7 stay undecided.

### MinGW

The small test program with known answers now gives the expected result for all seven functions. MinGW reaches variables through pointer slots and lists its initialisers between -1 and 0. Both are handled.

### Still wrong

- Go programs copy CPU flags in a start-up routine the trial only partly follows. One false alarm remains.
- One runtime library function tests a switch that is never turned on. It is recognised in most files, not in all.
- A check for the wrong feature, such as testing SSE4.1 and then using AVX, still counts as a check.
- The compiler runtime is recognised by six fingerprints taken from these files. Other compiler versions need their own.

## First version (by 10 January)

    rsoldcpu check app.exe plugin.dll --cpu nehalem
    rsoldcpu check new/ --cpu x86-64-v2 --old previous/

1. Read x64 PE files. Report 32-bit, ARM64 and .NET-only files as "not checked".
2. Take function limits from `.pdata`, exports and call targets, so no PDB is needed. Print how much code was decoded.
3. Give each function one result: `no check found`, `check found`, `undecided`, `no caller found`. Only start-up paths and files that never ask about the CPU raise an alarm.
   Modules named after a CPU level can be allowed by name, because their loader does the check.
4. Attach evidence: address, instruction, instruction set, call path from start-up, and the check that was found.
5. Know real processors, AMD included, and x86-64-v1 to v4.
6. Treat TZCNT as harmless, since old CPUs run it as BSF without a fault, but report LZCNT separately, since old CPUs run it as BSR and return a different number.
7. With `--old`, mark what the last release did not have.
8. Exit codes: 0 nothing found, 1 problem found, 2 could not check. `undecided` is always printed and never called a pass.
9. GitHub Action that runs the same command.

C++20, CMake, GPL-3.0-or-later. Zydis and Zycore (MIT) are the only dependencies.

## Dates

| Until | Work |
|---|---|
| 28 Dec | Run isa-check on the same 489 files and compare. Stop if it already separates checked from unchecked code well. |
| 2 Jan | PE reader, decoder, function limits, CPU table, tests with known answers from MSVC, Clang and MinGW |
| 7 Jan | Check detection, call paths, function pointers, MinGW start-up code |
| 10 Jan | Release comparison, exit codes, Action, first working version |
| 20 Jan | Heap-stored CPU information, Go programs, a third blind set, 32-bit files if time allows |
| 21 Jan on | Audit and bug fixes only |
| 23 Jan | Final version ready |

The first version is good enough when every start-up alarm in the new files has been read by hand and at most 1 in 10 is false, and when all known-answer tests pass.

Tests run locally first. GitHub Actions gets one short Windows job, started by hand or for a release, and no macOS job.

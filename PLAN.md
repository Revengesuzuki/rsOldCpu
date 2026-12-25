# rsOldCpu plan

Written 25 December 2026, last updated the same day. Status: no release code yet. The accuracy target is not met. The start of the first version waits for the isa-check comparison.

rsOldCpu answers one question about a Windows release: will this build still start on the oldest processor you promise? It lists newer CPU instructions per function, looks for a CPU check in front of them, and compares the result with the previous release.

## Is it worth building?

Not settled yet. The useful part is telling checked code from unchecked code, and the trial does not do that well enough so far. Listing instructions is already covered by other tools.

| Tool | What it does | What it leaves open |
|---|---|---|
| isa-check 0.2.0 (alpha, first PyPI release 23 Dec 2026) | Windows files, blame by symbol, CPU baselines, old/new comparison, exit code 1 | No control-flow analysis. It excuses only known runtime-library names. No AMD targets, no published false-alarm figures. |
| cpu-flag-binscan | Linux files, compares with the host or an exported CPU | No Windows files. Skips the AVX family by default. |
| bin-cpuflags-x86 | Lists features and instructions in one file | No CPU comparison, release comparison or check detection described. |
| wheel-isa-check | Linux Python wheels, CI gate, published accuracy | Skips Windows files. Judges the whole file. |

These rows come from READMEs and, for isa-check, its source. None of the tools has been run here yet. Running isa-check on the same files is the first task below, and it can still end the project.

## What the trial showed

A throwaway C++ program (Zydis for decoding) followed calls from the entry point and static initialisers, tracked CPUID results, and marked code that only runs behind such a check. Baseline: x86-64 plus SSE3 and CMPXCHG16B. Test files are x64 EXE, DLL, PYD and NODE files from public Python, npm and NuGet packages. Files over 60 MB were left out.

The first round used 489 files. It left 64 files undecided and 14 with unchecked exported functions. The second round changed the rules on those files, froze them, and then measured on two sets of packages that had not been opened before.

| Result per file | Development set | Set 1 | Set 2 |
|---|---|---|---|
| Files | 489 | 740 | 754 |
| Contain newer instructions | 155 | 195 | 176 |
| Alarm: newer code on a start-up path, no check | 2 | 1 | 6 |
| Alarm: newer code, and the file never asks about the CPU | 14 | 26 | 8 |
| Undecided | 39 | 38 | 49 |
| Every use behind a check | 76 | 128 | 111 |
| No caller found | 24 | 2 | 2 |

All three columns were measured with the same program and the same alarm rule: only start-up paths and files that never ask about the CPU raise an alarm. The code is in [trial](trial/README.md).

### Accuracy: the target is not met

The target is at most 1 false alarm in 10.

| | Set 1 | Set 2 | Both |
|---|---|---|---|
| Alarms | 27 | 14 | 41 |
| False or not confirmed | 3 | 1 | 4 (10%) |
| Alarms without modules named after a CPU level | 11 | 7 | 18 |
| False or not confirmed among those | 3 | 1 | 4 (22%) |

- The 10% comes from 23 modules whose file name already says AVX2, SHA or similar. Their loader picks them after its own check, so nobody needs a tool to find them. The 22% is the figure that counts, and it misses the target.
- Set 1 is no longer blind. Three causes of false alarms were found there and fixed, and the alarm rule was widened to files that only export newer code. Set 2 was not opened before those rules were fixed. Its 1 in 7 is too few alarms to prove anything.
- Before the fixes, set 1 had 22 alarms and 4 were false.
- 4 of the 37 right alarms contain only LZCNT. Old CPUs do not crash on it, they compute a different number.
- The rule also hides real problems. 5 undecided files contain the same functions as files with right alarms. 3 of them were confirmed by running the function under an old CPU model in QEMU, the other 2 say AVX in their name. 5 is a lower bound, since the other 82 undecided files were not read.
- 30 random "checked" results were read. 28 showed a CPU flag test, 2 could not be settled by reading. 10 of the 30 come from near-identical builds of one package, so this sample is weaker than it looks.
- None of the 25 modules named after a CPU level was called checked: 23 raised an alarm, 2 stayed undecided.

The four false alarms: a Go program copies its CPU flags in a way the trial loses. A runtime library function tests a switch that is never turned on. One library exports small helpers whose callers do the check. One large program was not settled and is counted as false.

### What the project needs to continue

rsOldCpu should go on only if two things hold. The comparison with isa-check has to show that isa-check cannot tell checked code from unchecked code on these files. A third set of packages, opened only after the rules are frozen, then has to give at least 30 alarms that are not named after a CPU level, with at most 3 false. Reaching that needs the Go and exported-helper cases fixed, and CPU information stored in objects followed far enough to bring undecided files from 23% to about 10%. If the third set misses the target by 20 January, the tool should ship only as a release comparison that lists new instructions and makes no claim about checks, or stop.

### Third set: rules frozen before it was opened

Frozen on 25 December 2026, 19:04 (UTC+3), commit 435e4db. SHA-256 of `trial.cpp`, `run.sh` and `verdict.py`, concatenated in that order: `8dbbcc17ec8cad0bc48b58b9e6707ed157cdc586f5545f092e7aec8b1853adc9`. The set is a list of 1,265 package names from PyPI, npm and NuGet, none of them measured before, SHA-256 of the list starting with `7c1d65549ffb85c3`. Files that also occur in an older set are removed by hash.

- Counted: alarms on files whose path does not name a CPU level.
- Right: the file has newer code that runs without a check in that file. A second disassembler and reading the path decide. LZCNT counts, although old CPUs compute a different number instead of crashing.
- Not settled counts as false.
- Pass: at least 30 alarms, at most 3 false. The number of packages behind them is reported too, because one package can bring many similar files.
- If it fails, the rules are not adjusted to this set.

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

### Other known gaps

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
| 20 Jan | CPU information in objects, Go programs, exported helpers, third blind set with the go or stop decision |
| 21 Jan on | Audit and bug fixes only |
| 23 Jan | Final version ready |

The first version is good enough when every start-up alarm in the new files has been read by hand and at most 1 in 10 is false, and when all known-answer tests pass.

Tests run locally first. GitHub Actions gets one short Windows job, started by hand or for a release, and no macOS job.

# rsOldCpu plan

Written 25 December 2026. Status: research and trial done, no release code yet.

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

A throwaway C++ program (Zydis for decoding) followed calls from the entry point and static initialisers, tracked CPUID results through registers and globals, and marked code that only runs behind such a check. Baseline: x86-64 plus SSE3 and CMPXCHG16B.

Test set: 489 x64 EXE, DLL and PYD files from the current Windows wheels of about 50 public Python packages. Files over 60 MB were left out.

| Strongest finding in the file | Files |
|---|---|
| No newer instruction | 335 |
| Newer code reached from start-up, no check found | 2 |
| Newer code in an exported function, no check found | 14 |
| Reached only through a pointer, undecided | 64 |
| Every use behind a check | 50 |
| No caller found | 24 |

So 154 files contain newer instructions, and 2 have an unchecked path from start-up. Both were checked by hand and neither was a false alarm; one of the two projects had announced a higher minimum CPU. The 14 exported cases were not checked by hand.

Old releases: 269 releases of the same packages, 2,481 files. Comparing neighbouring sampled releases gave 7 files with a new instruction set on a start-up path.

- 5 come from two projects whose whole build moved to SSE4.
- 1 is a module built for AVX2 on purpose, which its loader picks.
- 1 is a false alarm. A runtime library reads a CPU level that nothing in the file ever sets.

One package ships the same version twice, a normal build and an old-CPU build. With SSE4.2 and POPCNT allowed, the trial found 10 functions with AVX on start-up paths in the normal build and 0 in the old-CPU build.

Limits seen in the trial:

- 64 of 154 files end as "undecided", because the code is reached through a function pointer. This is the largest weakness.
- A small MinGW test program with known answers gave one false alarm and one missed static initialiser. MinGW reaches its CPU flags and initialisers differently.
- The rules were adjusted while looking at these same files. Accuracy has to be measured again on files not used so far.
- A check for the wrong feature, such as testing SSE4.1 and then using AVX, counts as a check.

## First version (by 10 January)

    rsoldcpu check app.exe plugin.dll --cpu nehalem
    rsoldcpu check new/ --cpu x86-64-v2 --old previous/

1. Read x64 PE files. Report 32-bit, ARM64 and .NET-only files as "not checked".
2. Take function limits from `.pdata`, exports and call targets, so no PDB is needed. Print how much code was decoded.
3. Give each function one result: `no check found`, `check found`, `undecided`, `no caller found`.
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
| 20 Jan | Fewer undecided results, measurement on at least 100 new files, 32-bit files if time allows |
| 21 Jan on | Audit and bug fixes only |
| 23 Jan | Final version ready |

The first version is good enough when every start-up alarm in the new files has been read by hand and at most 1 in 10 is false, and when all known-answer tests pass.

Tests run locally first. GitHub Actions gets one short Windows job, started by hand or for a release, and no macOS job.

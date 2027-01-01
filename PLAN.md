# rsOldCpu plan

Written 25 December 2026, last updated 31 December. Status: the third rule set passed the accuracy target on the fourth set (2 of 31 packages wrong, limit 3), after two rule sets had missed it. The first version gives the same verdicts as the trial. The current release is 1.0.0. The repository is public since 31 December.

rsOldCpu answers one question about a Windows release: will this build still start on the oldest processor you promise? It lists newer CPU instructions per function, looks for a CPU check in front of them, and compares the result with the previous release.

## Is it worth building?

Yes, since the fourth set. The useful part is telling checked code from unchecked code, and the trial now does that within the target. Listing instructions is already covered by other tools.

| Tool | What it does | What it leaves open |
|---|---|---|
| isa-check 0.2.0 (alpha, first PyPI release 23 Dec 2026) | Windows files, blame by symbol, CPU baselines, old/new comparison, exit code 1 | No control-flow analysis. It excuses only known runtime-library names. No AMD targets, no published false-alarm figures. |
| cpu-flag-binscan | Linux files, compares with the host or an exported CPU | No Windows files. Skips the AVX family by default. |
| bin-cpuflags-x86 | Lists features and instructions in one file | No CPU comparison, release comparison or check detection described. |
| wheel-isa-check | Linux Python wheels, CI gate, published accuracy | Skips Windows files. Judges the whole file. |

These rows come from READMEs and, for isa-check, its source. None of the tools has been run here. A comparison with isa-check on the same files was planned and is dropped, so how well it tells checked code from unchecked code is unknown.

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

All three columns were measured with the same program and the same alarm rule: only start-up paths and files that never ask about the CPU raise an alarm. The code was in `trial/`, which is deleted from main now. Its last state is in commit a9ede41.

The later sections call this the first rule set. A second rule set replaced it on the evening of 25 December, see below.

### Accuracy of the first rule set: the target is not met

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

### After the third set

The rule written before the third set said: if it misses, ship only a release comparison without any claim about checks, or stop. On 26 December this was changed to one more attempt with a fourth set, because a comparison alone is what isa-check already offers. The pass mark is not lower than before, see below.

### Second rule set: what the four false alarms and the undecided files showed

| Problem | Cause | Change |
|---|---|---|
| False alarm in a large program | The detection function returns its feature mask through the stack cookie check of MSVC. The trial threw the return value away at that call. This affected every file built with `/GS`. The mask is also built bit by bit behind CPUID tests, which the trial did not count. | Both are followed |
| False alarm in a Go program | A switch is set to a constant behind the check, and later code only reads the switch | A switch that is only ever set behind a check counts as CPU information |
| False alarm in a runtime library function | The switch that is never turned on sits 8 bytes behind an address the file takes | The address counts only up to the next variable that is written directly |
| False alarm for exported helpers | Callers outside the file do the check | No alarm if the file checks for the same instruction set elsewhere, or if the export names the CPU level |

On sets 1 and 2 this left 15 alarms on files not named after a CPU level, none of them known to be wrong. Six right alarms of the old rules became undecided: three in the development set, and three in set 1 whose names say the CPU level. Four files became new right alarms.

Real problems were missed in the undecided files for three reasons:

- The function is reached through a pointer and the file asks about the CPU for something else. Seen with POPCNT in an image codec that is built into six of the files, and with an SSE4.1 rounding function.
- A branch near the call looks like a feature test but is not, for example a `setjmp` result or a mode flag.
- The baseline itself is newer (x86-64-v2), so unchecked and checked code sit side by side.

The change for this is the open path: in a file that asks about the CPU, an alarm needs direct calls with no possible feature test on the way, or two such steps right above the function. On the three old sets it reported 12 such files and all 12 were right. On the third set it did worse, see below. The causes that stay undecided by design are a check behind a "is this usable" callback in a crypto library (11 files with the same function, one of them read) and function pointers stored in objects.

### Third set: rules frozen before it was opened

Frozen on 25 December 2026, 19:04 (UTC+3), commit 435e4db. SHA-256 of `trial.cpp`, `run.sh` and `verdict.py`, concatenated in that order: `8dbbcc17ec8cad0bc48b58b9e6707ed157cdc586f5545f092e7aec8b1853adc9`. The set is a list of 1,265 package names from PyPI, npm and NuGet, none of them measured before, SHA-256 of the list starting with `7c1d65549ffb85c3`. Files that also occur in an older set are removed by hash.

- Counted: alarms on files whose path does not name a CPU level.
- Right: the file has newer code that runs without a check in that file. A second disassembler and reading the path decide. LZCNT counts, although old CPUs compute a different number instead of crashing.
- Not settled counts as false.
- Pass: at least 30 alarms, at most 3 false. The number of packages behind them is reported too, because one package can bring many similar files.
- If it fails, the rules are not adjusted to this set.

### Third set: result

| | Files |
|---|---|
| Package names in the list | 1,265, of which 960 have Windows files |
| x64 files measured | 6,652 |
| Contain newer instructions | 1,941 |
| Every use behind a check | 1,415 |
| Undecided | 336 (17%, down from 24% with the first rule set on sets 1 and 2) |
| No caller found | 17 |
| Alarms | 173, of which 31 are on files named after a CPU level |

| Counted alarms | Files | Packages |
|---|---|---|
| All | 142 | 72 |
| Right | 101 | 44 |
| Wrong: there is a check, or the code can never run | 24 | 15 |
| Not settled, counts as wrong | 17 | 15 |

**Missed.** 41 of 142 is 29%, and 17% if every unsettled one were right. The limit was 3 alarms. 21 of the right ones are modules of one vendor library whose loader picks them, although their names do not say so. Without them it is 41 of 121, or 34%.

How they were judged: the 24 wrong ones each have a named cause that was checked in the file. Two of the right ones were run in QEMU, where they trap on Nehalem and work on Haswell, but only for a signalling NaN. For the other right ones the instruction counts and the listed path were looked at, not every path in the file.

| Cause of the wrong alarms | Files |
|---|---|
| The same runtime library switch that is never turned on. The fix for set 1 was too narrow for the way it is laid out here. | 10 |
| The check calls a function of the program's own core library, whose name the trial does not know | 5 |
| Random number function of the GCC runtime. CPUID is checked in a neighbouring function that the trial does not connect with it. | 4 |
| The CPU level goes through a jump table. The open path rule only looks at conditional branches. | 4 |
| The CPU flag arrives as a function argument | 1 |

The 17 unsettled ones were read on 26 December. 13 are wrong and 4 are right, which makes 37 wrong and 105 right. One of the 13 was no instruction at all: a jump table was read past its end and decoding started in the middle of an instruction. The result of the set does not change.

### Third rule set: what the wrong alarms and five practice sets showed

After the third set the rules were changed on its alarms until all 37 wrong ones were gone and 103 of the 105 right ones stayed. That proves little, since the rules were fitted to those files. So five practice sets were drawn from new packages. One file of every package with an alarm was read, the rules were corrected, then the next set was opened.

| Practice set | Packages opened | Packages with an alarm | Wrong or not settled |
|---|---|---|---|
| 1 | 810 | 24 | 1 |
| 2 | 810 | 29 | 3 |
| 3 | 810 | 19 | 4 |
| 4 | 900 | 20 | 1 |
| 5 | 900 | 14 | 3 |

12 of 106 is 11%, and every set brought a cause nobody had seen before. The causes, with those of the third set:

| Cause | Change |
|---|---|
| The conditional jump that leaves a function is the check itself | It counts as a possible test |
| The CPU level goes through a jump table, or a call returns it as a small number | Both count as possible tests |
| The check is in another module of the same program | Function names are matched more widely. Bits or a level that come from another module and guard newer code make the file one that asks. |
| Code after a call that never returns was read as a way into the checked branch | Such calls end the path |
| A large or aligned stack frame made the trial lose a CPU level kept on the stack | The stack is followed through both |
| Tables inside the code were read as instructions | Blocks with impossible instructions and overlapping readings do not count |
| The caller of an export has to check, and the library even offers a function for it | In files that ask, only paths from start-up raise an alarm |
| Standard library helpers exported by accident | No longer treated as entry points |
| .NET programs check when they start and stop with a message | Such files are undecided |
| Random number instructions, and `pow()` of the Microsoft runtime | No alarm. The second is printed as a note. |

The last practice set led to the change that matters most: in files that ask about the CPU, all wrong alarms of the practice sets came from exports and none from start-up. Dropping exports there costs real findings. Together with the other changes, about 1 in 7 packages with a right alarm is now undecided (21 of 151).

The two files with thousands of functions that seemed to contain a CPU check (13,352 and 3,194) were read. The tracking did not leak. The counter also counted compares with variables that nothing writes, in one file the same empty pointer 2,186 times. It now counts only branches on CPU information.

### Fourth set: rules and pass mark, written before it was opened

Frozen on 26 December 2026, 13:51 (UTC+3), before any file of this set was downloaded. SHA-256 of `trial.cpp`, `run.sh` and `verdict.py`, concatenated in that order: `9f2835461cc005cc6948449ec9890525ee9da0be370ab57c804f166fc2335915`.

The packages come from four lists: the 15,000 most downloaded PyPI packages, npm and NuGet search results for Windows binaries, and the Windows part of conda-forge. Packages measured before are taken out. What is left was put in random order with a fixed seed (20261226) before any of it was downloaded. The practice sets used the batches 0 to 8 and the places 780 to 1,979 of the npm, NuGet and conda lists.

- The fourth set is batches 9 to 12, 1,080 packages, SHA-256 of the batch list `eaf8c1f2c11bf37a75b523d961832c52093d4122868cfeca9419c81c3a488d99`. If fewer than 30 packages raise an alarm, further batches follow in order from a second list, SHA-256 `fda27b7602819b497528f7bb9d2481b203fd0e86d342e2c0c01f17d682fe3e57`, until 30 are reached. No alarm is read before that.
- Counted is a package, not a file. One package of practice set 1 raised 120 alarms, so files say little. A package counts when a file whose path does not name a CPU level raises an alarm.
- Up to three alarm files per package, picked at random with seed 4, are read with a second disassembler: the path to the first listed function, every test on it, and the CPU-related imports.
- A package is wrong if one of the files read is wrong or cannot be settled. Right means the file has newer code that runs without a check in that file. LZCNT counts, although old CPUs compute a different number instead of crashing.
- Pass: at least 30 packages, at most 3 of them wrong, however many there are.
- The rules are not adjusted to this set. A crash may be fixed if the rules stay the same, and it is written down.
- If it passes, work on the first version starts. If it fails, the result is written here and work stops.

### Fourth set: result

Measured and read on 26 December 2026 with the frozen rules. **Passed: 2 of 31 packages are wrong, the limit was 3.**

| | Batches 9 to 12 | First extension batch | Both |
|---|---|---|---|
| Packages in the list | 1,080 | 379 | 1,459 |
| x64 files measured | 4,413 | 971 | 5,384 |
| Contain newer instructions | 1,480 | 461 | 1,941 |
| Every use behind a check | 982 | 299 | 1,281 |
| Undecided | 381 | 97 | 478 (25%) |
| No caller found | 44 | 60 | 104 |
| Alarms, files | 73 | 5 | 78 |
| Alarms, packages | 26 | 5 | 31 |

Batches 9 to 12 gave 26 packages, too few, so the first extension batch was measured before any alarm was read. 6 packages were skipped because of their size. No alarm file is named after a CPU level. The rules were not touched and no crash had to be fixed.

| Right | Packages |
|---|---|
| POPCNT or LZCNT in library code, no check in the file | 9 |
| Built for AVX as a whole, no check in front | 8 |
| POPCNT in a memory allocator that runs at start-up | 6 |
| SSSE3 or SSE4.1 without a check, four of them while the file loads or starts | 6 |

| Wrong | Cause |
|---|---|
| A string search routine picks its AVX2 table by a flag bit that no code in the file ever sets | There is a check, and it can never choose the AVX2 code |
| A crypto library was linked without the function that picks the fast versions | Pointer tables still name the fast code, but nothing reads those tables |

What the result does not say:

- 2 of 31 is 6%. With so few packages the true rate can still be as high as 19% (95% limit).
- Some packages carry the same library, so the 31 are not fully independent. The six allocator cases have one cause.
- One right package stops with a clear message on old CPUs, but only when its main function is called. The SSSE3 code runs earlier, while the DLL loads.
- "Right" was judged by reading. None of these files was run under an old CPU model.
- The undecided share went up from 17% in the third set to 25%. The stricter rules bought fewer wrong alarms with more undecided files. On earlier sets they also moved 21 packages with right alarms to undecided.

Both wrong cases go into the known-answer tests of the first version.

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

- On x64 the first and the fourth argument of a call never carry CPU information into the called function, because two bit masks in `Walk::pass` count differently. Found on 26 December. Correcting it changes the rules and needs a new measurement, so it stays.
- In a file that asks about the CPU and is built with MSVC, code called directly from `main` is undecided. The runtime has branches of its own in front of `main`, and rule 13 wants two free call steps.
- A loop that ends with a compare for equality looks like a possible feature test. In a file that asks about the CPU, code behind such a loop in the same function is undecided instead of an alarm. The test programs built with MSVC and Clang showed it. Changing the rule needs a new measurement, so it stays for now.
- A check for the wrong feature, such as testing SSE4.1 and then using AVX, still counts as a check.
- Rule 7 reads the initial value of a switch as four bytes, also when the compare takes one or two. If a one-byte switch starts as 1, nothing writes it and the byte behind it is not zero, code that always runs comes out as "check found". Found on 27 December with a test program. Reading the right size changes no line of the report on 2,117 files. Corrected in 3.1.0.
- A program that looks at the processor when it starts and then refuses to run has all its code behind a check, so it counts as checked. Only the .NET message (rule 16) and the one of Go programs (a note) are recognised.
- A driver can ask Windows about the processor with `ExIsProcessorFeaturePresent`. The rules only know the name that ordinary programs use, `IsProcessorFeaturePresent`, so such a driver gets a wrong alarm. Found on 27 December with a driver built for this. None of the 122 drivers in the fifth round uses the function. Corrected in 3.1.0.
- Code that only runs after an exception, such as a `catch` block, is not read in programs from GCC, Clang and Rust. The way there is in the exception tables, which the program does not follow. A test program with AVX2 in a `catch` block passes with "nothing newer found". Found on 31 December. Reading that code would change the rules, so it stays and the README says it.
- Entries of the unwind table can lie inside of each other. Two of 4,393 files have such a table, and there a part of the code is not read. The function limits belong to rule 1, so only the share in the report was corrected.
- The older compilers of Intel put the cases of a `switch` into a table of one or two bytes for each. The program does not follow such tables. In one package built that way 336 libraries have between 37% and 84% of their code read. Found on 31 December. Following them would change the rules, so it stays.
- Tables of function pointers count only outside of code sections. When the linker has put the data into the code section (`/MERGE:.data=.text`), the functions in such a table come out as "no caller found". In a program without a relocation table (`/FIXED`) a function that is in such a table and has no entry in the unwind table is not found at all. Both were shown on 31 December with the test programs, linked by LLD in these ways. The rules are frozen, so it stays and the README says it.
- Large programs written in OCaml can be "not checked" because their functions overlap too much. Their tables for the garbage collector hold the address behind every call, and each one looks like the start of a function. Of three such programs in the eighth and ninth round two were like that.
- A file name with "avx" inside of a word, such as `NavXml.dll`, counts as named after a processor, so an alarm in it is only mentioned without `--strict`. Found on 31 December by reading the code, no such file was seen. Rule 14 is frozen, so it stays.
- The compiler runtime is recognised by six fingerprints taken from these files. Other compiler versions need their own.

## Undecided files after 0.1.0

### Development set and the rule for the decision, written before it was downloaded

Written on 26 December 2026, 16:57 (UTC+3). In the fourth set 25% of the files with newer instructions stayed undecided. The question is whether a change to the rules can lower that enough to pay for a fifth blind set.

- The set has 420 packages: 200 from the 15,000 most downloaded PyPI packages, 60 from npm, 80 from NuGet and 80 from conda-forge, drawn with seed 20261227. Archives go up to 80 MB and files up to 60 MB. SHA-256 of the list: `379986f18d63b70884f0fa18a59e7f32a92abeab9d237ab102668210a6793bc1`. Some packages may have been measured before, because the older lists are not kept. Nothing from this set can be part of a blind set.
- Undecided files are counted by package. Each package with undecided files weighs 1, split evenly among those files.
- The reason the program prints is counted for all of them. For the cause, 40 of the packages are picked at random (seed 5), with one undecided file each. Its first undecided function is read: the path to it, every test on that path, and whether the code is checked, unchecked or not settled. With fewer than 40 packages all are read.
- A rule change is worth a fifth set only if all of this holds:
  1. One change settles at least 20% of the undecided weight. That would bring 25% down to 20%.
  2. At least 20 packages with a newly settled file are read, and at least 95% of them are right. Not settled by reading counts as wrong.
  3. No alarm of this set gets lost and no known answer changes.
- If one of the three fails, the rules stay as they are and the reason is written here. The decision is made by 5 January.
- A fifth set would have the pass mark of the fourth, at least 30 packages with an alarm and at most 3 of them wrong, and its undecided share would have to be below 25%.

### Result: the rules stay as they are

Measured on 26 December 2026 with 0.1.0. All 420 archives could be read.

| | |
|---|---|
| Windows files | 3,549, of which 2,197 x64 files were checked |
| Contain newer instructions | 593 |
| Every use behind a check | 456 |
| Undecided | 109 files (18%) in 74 packages |
| Alarms | 27 files in 12 packages, not read |
| No caller found | 1 |
| Not measured | 1, see "Tangled files" below |

By weight, 79% of the undecided packages have one reason only: "reached through a pointer, which a check may have set". The causes in the 40 packages that were read:

| Cause | Packages |
|---|---|
| Checked. The answer is kept as a small number or a flag in an object, and a later call reads it there. Mostly checksum code in Rust programs. | 13 |
| Checked. Go: a string search never gets longer input on CPUs without AVX2 (5), a flag that is set in another function (2) | 7 |
| Checked. A function picks a table of methods or function pointers | 6 |
| Checked. CPU bits get lost in a global, an argument or another module | 5 |
| The program says that it stops on old CPUs | 1 |
| Not checked in the file: POPCNT in ordinary library code (4), one file built for AVX as a whole (1) | 5 |
| Not settled | 3 |

Four changes were tried outside the program:

| Change | Settles, by weight |
|---|---|
| Count a use as checked when every way to it, up to three calls back, passes a branch on a small number from an object or a jump table | 32% |
| Recognise known library functions by their instructions. Found in one half of the packages, tried on the other. | 11% |
| Count a use as checked when at least half of the calls to it are behind a check | 11% |
| The first change without jump tables of more than 16 entries and without plain tests for zero | 23% |

Only the first one is large enough. It settles files in 25 packages. All 25 were read, 24 are right, 96%. The wrong one is a POPCNT without a check behind a switch over 124 cases. No alarm could get lost, because the change only touches undecided results. So all three conditions are met.

It is still not adopted. The conditions had a hole: nearly all undecided code is checked, so a change that calls everything checked would be right most of the time as well. A counter-test was added after the reading. It applies the same change to ordinary functions without newer instructions in the same files, and 49% of them pass. The branch it looks for is nearly as common in front of unchecked code, so the change says little about the code behind it and could hide a good part of the real problems. In the sample it hides 1 of the 5. The strict form passes 31% of ordinary functions, and with 18 packages it is too small for the second condition.

No fifth set is measured. "Undecided" does not stop a build, and a wrong "check found" would hide the one result in eight that is a real problem. A later attempt has to pass the counter-test too: at most 5% of ordinary functions.

### Tangled files

The file that could not be measured has 37 MB and no unwind table. Function limits are then unknown, each function was read into the next ones, and the program used more than 7 GB. It now gives up when it has read one million instructions more than half the bytes of code passed so far. It reports such a file as "not checked" after about a second. The densest of the 2,197 files has 0.35 instructions per byte. The other 3,548 files give the same results as before, line by line. A test covers it.

### Branches named for undecided results

An undecided result now says which branch on the printed path may be the check. The rule is in [docs/rules.md](docs/rules.md). No result changes: on 842 files from public Python packages the report of 0.1.0 and the new one are the same, line by line, apart from the new lines.

One undecided result with a path was taken at random from each of the 25 packages that had any (seed 7), and the named branches were read:

| | Packages |
|---|---|
| The named branch is the check: a bit test on CPU flags, a stored level or a jump table over levels. 7 times the first one, once the second. | 8 |
| A check exists elsewhere. Four of them carry the same crypto library, which picks a table of functions much earlier. | 7 |
| "No branch on this path looks like a check", which is right, the check picks the pointer elsewhere | 1 |
| No check known: POPCNT or SSE4.1 in ordinary library code | 7 |
| Not settled | 2 |

Up to 12 branches were printed for this reading. Those after the second never were the check, so the program stops at two.

### Damaged export tables

An export table that claims four billion entries kept the program busy for more than a minute. It now stops at the first entry that is not in the file. A list of imports that points at itself ends too. A test covers the exports. 800 changed copies of two test programs ran under the address and undefined behaviour sanitizers without a crash, each in less than 8 seconds.

## 32-bit files

### Pass mark, written before any 32-bit file was downloaded

Written on 26 December 2026. Until this mark is met, 32-bit files stay "not checked" in every release.

1. The known-answer programs give the same answers as 32-bit programs, built with MinGW-w64, Clang and MSVC.
2. The rules for 64-bit files do not change. The report on 64-bit files stays the same, line by line.
3. The rules for 32-bit files are written down and tried on practice sets first. Nothing from a practice set can be part of the blind set.
4. The blind set is a list of packages with 32-bit Windows files from PyPI, npm, NuGet and other public sources, in random order with a fixed seed. The hash of the list and of the sources is written here before the first file is downloaded. If fewer than 30 packages raise an alarm, further packages follow in the order of the list, and no alarm is read before that.
5. Counted, read and judged as in the fourth set: by package, up to three alarm files each, not settled counts as wrong.
6. Pass: at least 30 packages with an alarm, at most 3 of them wrong. At most 35% of the files with newer instructions are undecided.
7. A miss is written down as it is. The rules are not adjusted to the blind set.
8. If this is not finished by 20 January, 32-bit files stay "not checked" in the final version.

The default oldest processor stays `windows10`. 32-bit Windows 10 itself asks only for SSE2, so an SSE3 instruction in a 32-bit program is not reported unless a processor without it is named, such as `x86-64`.

### State on 27 December

The program reads 32-bit files when `--x86` is given. Without it they are "not checked" as before. The rules are those for 64-bit files and rules 19 to 27. What differs:

- Function starts come from the entry point, exports and call targets. A pointer into code counts as a start only if nothing else has read that code, because jump tables look the same.
- A constant that is an address in the file counts like LEA on x64. With a relocation table only relocated constants count.
- Arguments are ECX and the first three stack slots. Values pushed for a call are followed until the call. The program looks at the RET of the called function to know who cleans up the stack. For other modules it goes by the ADD ESP behind the call.
- A pointer check looks like a check of a small number, since both have 32 bits. Such code is undecided more often than on x64.

All known answers pass with MinGW-w64, Clang and Visual C++ as 32-bit programs, 14 answers with each. The Windows job builds the test programs as x64 and as 32-bit programs (about 3 minutes). Visual C++ makes no AVX code of one of the old test loops in a 32-bit program, so two loops use another operation now. 600 damaged 32-bit copies ran under the sanitizers without a crash, the slowest took 10 seconds. On 1,295 x64 files from Python packages the report is the same as that of 0.1.1, line by line.

### Practice sets

The packages come from PyPI (the 15,000 most downloaded projects and 60,000 others, only those with a `win32` wheel), npm, NuGet (packages with a DLL or EXE in a 32-bit folder), the `win-32` channels of conda and the 32-bit part of MSYS2. They were put in random order with fixed seeds and split into a practice and a blind part before any was opened. Packages with nearly the same name are in the same part.

One file of every package with an alarm was read, the rules were corrected, then the next set was opened.

| Practice set | Packages opened | With 32-bit files | With an alarm | Wrong |
|---|---|---|---|---|
| 1 | 450 | 320 | 3 | 2 |
| 2 | 850 | 604 | 10 | 5 |
| 3 | 1,237 | 916 | 23 | 5 |
| 4 | 900 | 520 | 2 | 2 |
| 5 | 974 | 530 | 6 | 1 |
| 6 | 1,500 | 865 | 6 | 0 |

| Cause | Packages | Rule |
|---|---|---|
| Function pointers between -1 and 0 were taken for a constructor list of MinGW | 5 | 21, 26 |
| The check is a compare with a switch that nothing sets, loaded into a register first | 2 | 20, 23, 24 |
| Code without optimization keeps the answer of the check in a local variable | 3 | 27 |
| A table of floats or a single pointer lies in front of a table that nothing reads | 2 | 22 |
| A jump table was read as code | 1 | 20, 21 |
| A crypto library was linked without the function that sets its CPU flags | 1 | 25 |
| A hash module keeps its answer in an object, and in a 32-bit program that answer is always no | 1 | none |

The rules are 19 to 27 in [docs/rules.md](docs/rules.md). With the last ones no right alarm of the sets 2 to 5 is lost. In set 3 15% of the files with newer instructions are undecided.

### Blind set: frozen before it was downloaded

Frozen on 27 December 2026, 01:00 (UTC+3). The pass mark is the one above.

- SHA-256 of all files in `src/`, concatenated in alphabetical order: `3d31ddb80231f9b041370c3d44c97e27be9d11666371a62fcb17b3d9e080e192`.
- First list: 3,650 packages, SHA-256 `9abc8419a4932cc2af274972dbe50063db71b5f0eedcff32373428cc5aa92f71`. It is the blind part from which no practice set was drawn.
- Second list: 3,726 packages, SHA-256 `f2bd86ce8e3273e5407a8eded858dda9b322be747b1c511c941960d1f09a0125`. Used only when the first one is empty. Practice set 6 is the beginning of the same list.
- Archives go up to 80 MB and files up to 60 MB, as in the practice sets. A file gets 5 minutes and 9 GB.
- The lists are measured in batches of 600 packages. Only the number of packages with an alarm is looked at until it reaches 30. The batch that reaches it is the last one, and every package with an alarm in all batches is read.
- Up to three alarm files of a package are read, picked at random with seed 4.
- If the set passes, 32-bit files are checked in the next release without `--x86`. If it fails, they stay "not checked", the result is written here, and there is no second blind set before 20 January.

### Blind set: result

Measured on 27 December 2026 with the frozen rules. **Missed: 5 of 34 packages are wrong, the limit was 3.** 32-bit files stay "not checked". `--x86` stays as an option and says so.

| | |
|---|---|
| Packages in the list | 3,650, all six batches of the first list |
| 32-bit files measured | 12,388 |
| Contain newer instructions | 3,140 |
| Every use behind a check | 2,410 |
| Undecided | 529 (17%, the limit was 35%) |
| No caller found | 57 |
| Alarms | 144 files in 34 packages |
| Not measured | 31 |

After five batches there were 27 packages, so the sixth one was measured before any alarm was read. No rule was touched.

| Wrong or not settled | Packages |
|---|---|
| Two builds of the same network library: the table with the SSSE3 code lies behind the plain table, and no code refers to it. Rule 22 ends a read behind one pointer, but not when the address of the first table is stored. | 2 |
| The hash module of Python for MinGW, the same cause as in practice set 5. It is another version under another package name. | 1 |
| A table of pointers into data led to bytes that read as one AVX-512 instruction | 1 |
| An image tool imports the function that returns the CPU level. The name was not recognised, and whether that check covers the code was not settled. | 1 |

Right are 29. They are POPCNT or LZCNT in library code (13), files built for AVX or with AVX start-up code (10) and SSSE3, SSE4.1 or BMI2 code without a check (6). They were judged by reading, for the clear ones only the listed path and the instruction counts. None was run under an old CPU model.

What follows: no second blind set before 20 January, as written above. The four causes are known, so a later attempt can start with them. The second list has not been opened and can be used then.

## Damaged and unusual files, 0.1.2

Written on 27 December 2026. No alarm rule changed. The report on 2,066 files from 196 Python packages is the same as that of 0.1.1, line by line, except for the last line of five files that have no unwind table.

| Bug in 0.1.1 | Now |
|---|---|
| A program packed with UPX passed with "nothing newer found" and exit code 0, although its own code was never seen | "not checked". The sign is a start in a writable section and an empty section for code next to it. |
| ARM64EC files say x64 in their header. Their ARM code was read as x64 code. Of seven such files from two public packages four passed with "nothing newer found". | "not checked", recognised by the pointer in the load configuration |
| With `--old`, only the first 20 findings of a file are printed, and new ones could be among the hidden ones | New findings come first |
| `App.dll` and `app.dll` did not match with `--old`, so old problems counted as new | They match |
| With `--old`, nothing said that the previous release has no such file | A note says it |
| A file without an unwind table had "decoded 0.0% of the listed code" | "no unwind table to compare with" |
| Whole files were read into memory, installers of several GB too | Only the part that belongs to the program |
| A library of 290 MB needed more than 6 GB of memory | 3.6 GB. Two other large files need a third less than before. |
| One function with 20,000 tests in a row took 39 seconds, and the time grows with the square of that number | The program gives up after a number of steps that depends on the file size and says "not checked". No file in the packages needed more than 40% of the smallest limit. |
| Control characters in the names of exports went to the terminal and the log | Printed as `?` |
| The search for messages could read one byte past the end of the file | It stops in time |
| `--jobs 4x` was taken as 4 | Wrong use, exit code 2 |
| Paths of more than 260 characters | The Windows program asks for long paths. The Windows job checks one. |

Damaged copies: 4,000 of 64-bit files and 1,500 of 32-bit files under the address and undefined behaviour sanitizers, and 16,300 more without them. The damage went to random bytes, headers, section tables, directories, unwind tables, data, code and file length. No crash. The slowest took 24 seconds. Hand-made files with 60,000 sections, 40,000 functions that call each other, 20,000 overlapping unwind entries and 3 GB of extra data behind the program end within a second or two.

## Final audit

### Fifth measurement of 64-bit files, written before any package was downloaded

Written on 27 December 2026. The rules are frozen and stay as they are, whatever comes out. This measures the released 0.1.2 on places that no set has used: RubyGems, Maven Central and the Windows packages of CRAN.

- SHA-256 of all files in `src/`, concatenated in alphabetical order: `79d5ce7b2f9a03d01b1a9820073aef43f2251e0f310949c141fe562c8af6e6db`.
- The list has every gem with a version for `x64-mingw`, every Maven artifact that a search for seven usual Windows names finds (at most 2,000 for each name) and every CRAN package with compiled code. Of each package only the newest version is in it. The three parts were shuffled with seed 20261228 and take turns: Maven, gem, CRAN. 6,515 packages, SHA-256 `16531020101509dbcc8f412992991530dc4dc38bdbb89df1396b663cfc9e9a36`.
- Archives go up to 80 MB and files up to 60 MB. Files that are also among the 2,066 files above are left out, and so are files that an earlier package of this list had.
- The list is measured in batches of 100 packages. The batch in which the number of packages with an alarm reaches 20 is the last one, or the batch that reaches 1,500 packages. No alarm is read before that.
- Counted are packages with an alarm in a file whose path does not name a CPU level. One such file of each is read, picked at random with seed 4: the path to the first listed function and the tests on it.
- Wrong or not settled by reading counts as wrong. The target is the old one, at most 1 in 10.

### Fifth measurement: result

Measured and read on 27 December 2026 with the frozen sources. **6 packages with an alarm, none of them wrong.** All 1,500 packages were used up before 20 alarms were reached, so this says little by itself: with 6 alarms the true share of wrong ones can be as high as 39% (95% limit). Together with the fourth set it is 2 of 37, at most 16%.

| | |
|---|---|
| Packages opened | 1,500, of which 168 had no new Windows file, were too large or could not be downloaded |
| x64 files checked | 3,767 |
| Contain newer instructions | 910 |
| Every use behind a check | 517 |
| Undecided | 300 (33%, more than the 25% of the fourth set) |
| No caller found | 87 |
| Alarms | 6 files in 6 packages |
| Not checked | 361 32-bit files, 168 .NET, 6 damaged, 5 ARM64, 1 packed, 1 without an unwind table |

Right are four libraries built for AVX (in two of them the first listed function is an initialiser), an exported function with AES instructions and a memory allocator that runs POPCNT at start-up. No path had a test for the CPU. The files were read, not run. The six damaged files have a section behind the 2 GB limit.

### First round: every source file read again

Seven findings. The first three have a test that fails with 0.1.2.

| Finding in 0.1.2 | Now |
|---|---|
| `submit.exe` and `frozen3.dll` counted as named after a processor, because "submit" has "bmi" in it and "frozen3" has "zen3". Their alarms were mentioned only, and the exit code was 0. | "bmi" and "zen" count at the beginning of a word only, and "sapphire" only as "sapphirerapids". No alarm of the fourth set had such a name, so its result does not change. |
| "check: branch at" named the first check of the calling function, even when another one guards the code. That was so for 11,322 lines of the report on the 2,066 files. | The nearest check that decides whether the code runs |
| `rsoldcpu check --help` was wrong use | Prints the help |
| The summary did not say that files named after a processor are not counted | It does, and names `--strict` |
| "32-bit x86" gave no hint | It names `--x86` |
| The README did not say that AMX, TSX, SHA-512 and some others are not noticed | Listed under "How far to trust it" |
| The example in the README left out two lines of the output, and nothing said where the Windows program comes from | Both corrected |

The commands and exit codes in the README were tried with a build of the 0.1.2 sources on Linux. On Windows the release job ran the released program through the action: a clean program, one with a problem, and the same one with `old`. The other commands were not tried with the released Windows file.

### Second round: 0.1.3 read again

Nine findings in the program and its jobs, and three gaps in the README. The first seven have a test that fails with 0.1.3.

| Finding in 0.1.3 | Now |
|---|---|
| A file that breaks off in the middle, as after a failed download, was read as far as it goes. The first tenth of a test program with unchecked AVX2 code passed with "nothing newer found" and exit code 0. | "damaged, a part of the file is missing", exit code 2. Only the padding behind the last section may be missing. None of 2,117 files from Python packages is cut off. |
| .NET libraries for every processor type have x86 in their header. They were called "32-bit x86, see `--x86`". Newtonsoft.Json is one. | ".NET code only" |
| Which way to a function the report shows depended on the order in a hash table, and that differs between compilers. With another hash function 4,006 lines of the report on the 2,117 files changed, all of them paths and named branches. So the Windows program can name other ones than a build for Linux. | The order of the addresses decides |
| With one file on each side, `--old` compares them whatever their names are, and nothing said so | A note names the other file, and the README has the rule |
| `--old ""` was ignored, so an unset variable in a script turned the comparison off | Wrong use, exit code 2 |
| `check a/app.dll b/app.dll` printed "app.dll" twice | Files with the same name are listed with their folders |
| Bytes in export names that are no UTF-8 went to the output, and a program that reads the report as UTF-8 stops there | Printed as `?` |
| The action cut a report of more than 500,000 bytes in the middle of a line. The last line with the numbers was missing, and the summary page took the end mark for text. | The cut is marked and the last line is kept. Tried on Linux with stand-ins for `gh` and the program. |
| The release job attached the license texts of the Windows build, which can be older than the release, and did not compare the version in `CMakeLists.txt` with the tag | It takes the texts of the release and compares the version |

The README did not say which files of a folder are looked at, that TZCNT is not reported, and that the contents of an installer are not seen.

The faster search from 0.1.3 was compared with a plain version of rule 5 on 300,000 random graphs with 1.8 million blocks. No difference. The names kept for called functions cannot get old, because no function is added after the first one is looked up.

No alarm rule changed. On the 2,117 files (2,110 of them x64), and on 605 files from 32-bit packages with `--x86`, the report is that of 0.1.3 line by line, except for paths and named branches. They may be other ones because of the third finding. 1,000 more damaged copies ran under the sanitizers without a crash.

One gap in a frozen rule came up and stays, see "Other known gaps": rule 7 reads four bytes of a switch that has one.

The tests for `--old` run on Windows now too.

### Third round: damaged and unreadable input

Eight findings. Each has a test that fails with 0.1.4, except the help text. The one in the action was shown with a stand-in for the program that stops in the middle of a line.

| Finding in 0.1.4 | Now |
|---|---|
| An empty `.dll`, one that starts with zeros, one cut off in front of its PE header and a Git LFS pointer were "not a Windows program". Next to a healthy file the exit code was 0. | Damaged, with the reason, exit code 2 |
| A file of full size with zeros in the place of its code or tables, as after a download that broke off, passed with "nothing newer found" | Damaged, when a function in the unwind table is empty or holds 1,024 zeros in a row, when the import, relocation or unwind table is empty, or when a page of relocated addresses is |
| Headers that contradict each other were read as far as they went, and the code was not found | Damaged, when there is no section, when the start or an important table lies outside of the sections, when there is a gap between sections or when the unwind table names places without code |
| A cut-off ARM64 file was "ARM64" and nothing else | Damaged |
| In a folder, a link that leads nowhere and a link to another folder were left out without a word | Listed. The first cannot be read, exit code 2. The second is "not checked" and not followed. |
| When the report could not be written, for example on a full disk, the exit code was 0 | "cannot write the report", exit code 2 |
| If the program stopped in the middle of a line, the end mark on the summary page of the action was text | The mark has a line of its own |
| `--help` said that exit code 2 means "something could not be checked". A file that is "not checked" does not change the code. | It says what the README says |

How it was tried: 8 programs with known results were cut at 45 places, filled with zeros from 24 places to the end and in 25 blocks, replaced by zeros or by a Git LFS pointer, and every byte pair of the PE header and the section table was set to three values. That makes 7,776 copies, each checked together with a healthy file. With 0.1.4, 305 of them passed with "nothing newer found". Now 17 do, all with one changed pair of bytes in the headers. A changed byte in the code cannot be noticed at all, and the README says so.

The limits were set on the 2,661 programs in the two sets of the second round and then tried on 1,086 files from npm and NuGet. There, four debug builds were called damaged by mistake, because Visual C++ leaves room at the beginning of their unwind table. After that fix the reports on all three sets are the same as with 0.1.4, line by line. 1,500 more damaged copies ran under the sanitizers without a crash.

The README was followed from top to bottom with a fresh Linux build of these sources. All commands and exit codes were right. It did not say where the built program is, that links to folders are not followed, and what damage is noticed. The released Windows program was not used for this, it only runs in the Windows and release jobs.

No alarm rule changed.

### Fourth round: kinds of files not looked at before

Seven findings. Five have a test that fails with 0.1.5. The one about junctions was found by reading the library of Visual C++ and has a test that only runs on Windows, and there it was not tried with 0.1.5. The one about Go was shown with programs built for this.

| Finding in 0.1.5 | Now |
|---|---|
| Three working programs from public packages were "damaged, its unwind table does not fit its code". GNU ld had left 2 of 3,761, 8 of 1,803 and 7 of 125 entries for functions that it dropped. | Damaged when more than a tenth of the entries name places without code |
| Only UPX was recognised as a packer. 27 files packed with Petite and one packed with Themida passed with "nothing newer found" and exit code 0 when `--x86` was given. A 64-bit file packed with Petite was "damaged". | "not checked, packed". The sign is a section in front of the start-up code that holds compressed data and gets larger in memory. |
| In a folder, a Windows program with any other ending than the nine in the README was left out without a word. Ruby extensions end in `.so`, those of OCaml in `.cmxs`. | Every file that starts as a Windows program does is looked at |
| On Windows, a junction to another folder was left out without a word, because it is no symbolic link | Listed as "not checked", as a link is |
| A program that was copied as text (line ends changed, or every byte above 127 replaced) was "not a Windows program", and next to a healthy file the exit code was 0. One published package has such a DLL. | Damaged, exit code 2. The sign is the DOS message of Windows programs without the header that belongs to it. |
| The split-off debug information of a program (`app.exe.debug`) was "damaged" | "not checked, debug information only" |
| Go programs built with `GOAMD64=v2` or higher look at the processor when they start and refuse to run on an older one. All their code is behind that check, so they passed as "checks only" and nothing said that they do not start. | A note names the level. The result stays, because the rules are frozen. |

The files are 17,688 Windows files from 886 Ruby gems, 570 Maven files, 641 conda, 664 NuGet, 501 npm and 67 Chocolatey packages, four versions of Lazarus, and 70 programs built here with ten versions of Go from 1.10 to 1.25. Installers were opened without running them. 12,254 of the files are x64 or 32-bit programs with code of their own. Among them are 221 with the debug runtime of Visual C++, 290 Go, 222 Free Pascal, 21 Delphi, 43 OCaml and 1,029 Rust programs, as far as strings in them tell.

All 17,688 went through the reading of the headers, the search for damage and the search for packers, with 0.1.5 and with the new version. 35 results differ, all of them in the table. Seven files are damaged now, and rightly so: the DLL copied as text, and six with a debug section behind the 2 GB limit. The whole report was compared on 3,313 of them, with `--x86`. It is the same line by line, except for five files that are packed or hold debug information only, seven with the new note, and the counts of the files. Nine programs of 40 to 163 MB, which the measurements had left out, took between 4 and 75 seconds each.

The damage test of the third round was repeated on three test programs with 3,901 copies. No copy that was damaged with 0.1.5 passes with "nothing newer found" now. Two with one changed pair of bytes in the headers are read as far as they go and still raise the alarm. 1,358 damaged copies of a packed file and of one with stray entries ran under the address and undefined behaviour sanitizers without a crash.

GitHub was not a source this time, so programs that are only published there are missing. No alarm rule changed.

### Fifth round: drivers, firmware, packers and more languages

Eight findings in the program and two gaps in the README. Each of the eight has a test that fails with 0.1.6.

| Finding in 0.1.6 | Now |
|---|---|
| 17 programs of the Swift toolchain were "damaged, a part of the file is empty". LLVM keeps a table inside of a function, and 1,489 zeros in a row are in it. | A function is empty when it starts with 16 zeros or has 4,096 of them in a row. None of the x64 files starts one with as many as 8. |
| Working EFI programs, 21 files, most of them from Ubuntu and Debian, were "damaged, its headers contradict each other". They have gaps between their sections, which Windows would not take and the firmware does. | The test for gaps is left out for EFI programs. Where the padding of a section reaches into the next one, the next one counts. |
| Two 64-bit programs protected with VMProtect were "damaged, its unwind table does not fit its code" | "not checked, packed". The sign is a section for code that has no content and cannot be written. |
| 32-bit code in a section that is not marked for code was not read. With `--x86` a file packed with ASPack and one more passed with "nothing newer found" and "0 functions". | The section with the start is read as code. The packed one is "not checked, packed". |
| A working installer was "damaged, a part of the file is empty", because its relocation table points at nothing. Windows does not look at the table of such a program. | It is checked. A table that is there and starts with zeros is still damage. |
| A signed file that breaks off in its signature passed. Of a driver cut at 45 places, 10 copies did. | Damaged. None of 3,122 signed files is called that by mistake. |
| Programs of Delphi that were copied as text were "not a Windows program". Their DOS message is another one. | Damaged, as other programs copied as text are |
| In a folder, a damaged driver (`.sys`) was left out without a word | `.sys` is one of the endings that are always looked at |

The README did not say that the rules are untested on drivers and EFI programs, and that XOP, FMA4 and TBM count as one group.

The files are 14,351 Windows files: 672 MSYS2 packages, 498 CRAN packages, 2,082 from NuGet, 1,873 from Chocolatey and 714 files out of their installers, 114 packages of Ubuntu and Debian with EFI programs, kernels, Wine and NSIS, the virtio drivers, the Sysinternals programs, the toolchains of Swift 6.0.3, D (2.079 and 2.109) and Nim (1.6 and 2.2), and the demos of VMProtect and Enigma. Nothing was run. 8,006 of them are x64 or 32-bit programs with code of their own, among them 122 x64 drivers and 86 x64 EFI programs. Programs packed with Enigma were recognised before. No program packed with MPRESS could be had in this round.

All 14,351 went through the reading of the headers and the search for damage and packers, with 0.1.6 and with the new version. 42 results differ, all of them in the table. The whole report was compared on 4,896 files, with `--x86` and `--all`. It is the same line by line, except for 20 files in the table. The slowest file, 153 MB, took 45 seconds.

The damage test was repeated on six programs with 6,072 copies. No cut-off copy that was damaged with 0.1.6 is read now, and 10 more are damaged. 71 copies with one changed pair of bytes in the headers were damaged and pass now: 55 of an EFI program, where gaps are allowed, and 16 where the damaged value is one that does not keep Windows from starting the program. 13 copies of the packed file with zeros in it are "packed" and no longer "damaged". 2,171 damaged copies ran under the address and undefined behaviour sanitizers without a crash.

No alarm rule changed. The round was not clean, so the count of clean rounds starts again.

### Sixth round: stripped files, driver tables, APX and the share that was read

Four findings in the program and three gaps in the README. Each of the four has a test that fails with the code of the fifth round.

| Finding after the fifth round | Now |
|---|---|
| A signed library that GNU strip had worked on was "damaged, a part of the file is missing". Strip takes the signature away and leaves its address in the header. | It is checked. When nothing follows the program, the signature was removed. When something follows and breaks off, the file is still damaged. |
| A driver with a table for AES among its variables was "not checked, packed". Drivers start in a section behind their data, and such a table looks like compressed data. 22 of the 5,570 files have that order of sections, none of them such a table, so this was shown with a file made for it. | Data counts as a compressed program only when no code in front of the start-up code can be read |
| A program built by Clang with `-mapxf` passed with "nothing newer found". Zydis does not know APX, so its functions ended where they began. | "undecided" with a note, when at least a quarter of the places that cannot be decoded start like APX instructions. In 4,393 x64 files it is at most 1 in 7, where tables are read as code. |
| "decoded 20.9% of the listed code" for a program of which 66.8% were read. Overlapping entries of its unwind table counted more than once. And a program of which less than half was read passed without a word about it. | Every byte counts once. Below 70% a note says that newer instructions in the rest are not noticed. |

The README did not say that code behind an exception is not read, that APX cannot be read, and what the share in the last line means.

The files are 5,570 different Windows files, most of them from places that no round had used: 633 packages of Cygwin, 606 of MSYS2 with programs in SBCL, Crystal, Ada, COBOL, Chicken, OCaml, Prolog and others, the toolchain of GHC 9.8.4, programs built here with Zig 0.17.1, the driver kit and the SDK of Windows, and 24 packages from Chocolatey with drivers. Nothing downloaded was run except the Zig compiler. All of them went through the whole report with `--x86` and `--all`, before and after the changes. No verdict and no finding differs. 15 files have the new note about the share, and the share itself changed in 271 files, in 100 of them by more than one point. The slowest file took 38 seconds. 16 are x64 drivers. None raised an alarm.

900 damaged copies of five programs ran under the address and undefined behaviour sanitizers without a crash, once as they are and once with `--x86`. Four programs were cut at 120 places each, and all 480 results are the same as before. The program was read file by file again. Three things that belong to frozen rules came up and stay, see "Other known gaps".

No alarm rule changed. The round was not clean, so the count of clean rounds starts again.

### Seventh round: packages of Conda, and files without an unwind table

One finding, with a test that fails with the code of the sixth round.

| Finding after the sixth round | Now |
|---|---|
| A program of 7 MB built with Go 1.9 passed with "nothing newer found". One of its functions had been found, and less than 0.1% of its code read. It has neither an unwind table nor relocations, and it starts with a jump to an address in a register. With `--x86`, 3 of 406 32-bit files passed in the same way. | "not checked", when there is no unwind table, nothing newer was found and less than a quarter of the code sections was read. The last line names the share for these files too, and below 70% there is the same note. Bytes that can be padding do not count, and files that also have .NET code are left out. |

The files are 1,641 x64 and three 32-bit programs out of 293 Conda packages. x64 files without an unwind table are far apart: 0.0% and 2.2% of the code was read in two Go programs, 96.9% and more in the other four. The one with 2.2%, built with Go 1.6, keeps its result, because newer instructions were found in it, and has the note. The reports on these files and on the 406 32-bit files of the sixth round are the same as before, apart from the texts in the table.

The 900 damaged copies and the 480 cut ones of the sixth round ran under the sanitizers again, with and without `--x86`, without a crash.

No alarm rule changed. The round was not clean.

### Eighth round: code outside of the unwind table, stripped debug files and large GCC programs

Five findings in the program and two gaps in the README. Each of the five has a test that fails with the code of the seventh round.

| Finding after the seventh round | Now |
|---|---|
| The share in the last line only counted code in the unwind table. A library with 8 MB outside of it passed with "decoded 99.6% of the listed code", and so did a video decoder and a Python module whose assembly or GCC code, three quarters of the file, is in no table. | When less than 70% of the code sections was read, the line gives that share, with the same note as before. Below 25% the file is "not checked" if nothing newer was found. |
| Large programs built by GCC, `libpython3.14.dll` of MSYS2 among them, were "not checked: no unwind table, and its functions cannot be told apart", although they have a table. GCC moves the rare parts of a function away, and each jump into such a part reads the rest of it again. | Twice as many instructions are allowed for each byte when there is a table, so three of five such files are read now. For the other two, `lto1.exe` of GCC 16 and the compiler of Haxe, the message no longer says that there is no table. |
| The split-off debug information of a program was "packed" or "damaged" when it holds only symbols or when the library has no start-up code | "debug information only" |
| A signed program was "damaged, a part of the file is missing" after `strip -g`, which takes the signature away and leaves the symbols | It is checked when the symbols are the last thing in the file |
| An export that is in another library was taken for code when the export table is in the code section. A 32-bit library of the Microsoft runtime that only has such exports was "not checked" with `--x86`, and others had the note about code that was not read. | Such an export is no function, and the table does not count as code |

The README did not name LAHF, RDTSCP, MOVDIRI and the XSAVE family among the instructions that are not noticed, and did not say that many EFI programs are not checked.

The files are 6,288 different Windows files: Firefox 3.6, 52 and 162, VLC 2 and 3, Blender 2.79 and 5.3, LibreOffice, GIMP 2.8, Wireshark, Nmap, VirtualBox, MariaDB, PHP 5.6 to 8.6, Racket, Julia, KDiff3, Java 8 and 25, Visual Studio Code, GTK 2 for 64-bit Windows, six versions of Go from 1.3 to 1.24, 48 packages of Ubuntu with EFI programs, kernels and Wine, 86 packages from Chocolatey, and 450 files out of 111 MSYS2 packages. Nothing was run. MPRESS, which the fifth round could not get, packs itself with its own method and is recognised.

All of them went through the whole report with `--x86` and `--all`, before and after the changes. The findings are the same in every file. 21 files have the new share and the note, five are debug information now, one is "not checked" and three Python libraries are read. The change for exports was compared on the 99 files that have their export table in the code section. The slowest file took 52 seconds.

1,080 damaged copies of six files ran under the address and undefined behaviour sanitizers without a crash, once as they are and once with `--x86`. Four programs were cut at 120 places each, and all 480 results are the same as before.

No alarm rule changed. The round was not clean. The eight rounds found 7, 9, 8, 7, 8, 4, 1 and 5 faults in the program.

### Ninth round: 0.1.7 on new kinds of programs, and very large files

One finding in the program and three gaps in the README.

| Finding in 0.1.7 | Now |
|---|---|
| A library of 406 MB took more than nine minutes, and a program of 34 MB built with GHC 79 seconds. For each jump table the program went through all tables found so far to see where the next one begins. | It looks up the next one directly. The library takes 2 minutes 42 seconds, the program 2 seconds. The tests, one of them with 60,000 jump tables, take 26 seconds with the old code and less than 2 with the new one. |

The README did not say that functions behind pointers can be missed without a relocation table, that pointer tables inside of a code section are not followed, and that some OCaml programs are not checked.

The files are 15,088 different Windows files: Octave, Emacs 26 and 30, the Tor browser, Erlang 17 and 23, Rust 1.0 and 1.90, Node.js 0.10 to 24, Python 2.7, 3.5, 3.14 and 3.16, Krita with its debug files, digiKam, LabPlot, GCompris, Qt Creator, MuseScore, OpenOffice, Deluge, the Gecko and Mono packages of Wine, packages from npm (programs of Bun, Deno, Dart, GraalVM, OCaml, Elm and others), 90 from PyPI, 63 from NuGet with .NET compiled ahead and C++/CLI, and 17 programs built with Cosmopolitan that run on several systems. Nothing downloaded was run. 4,670 were not checked, nearly all of them .NET. None was called damaged. 46 have an alarm.

8,767 of the files went through the whole report with `--x86` and `--all`, with 0.1.7 and with the change. The reports are the same line by line. 900 damaged copies of six files ran under the address and undefined behaviour sanitizers without a crash, once as they are and once with `--x86`. The two test programs were linked by LLD in 20 more ways: merged sections, other alignments, as a driver, as an EFI program, without relocations. The gaps above came from there.

No alarm rule changed. The round was not clean. The nine rounds found 7, 9, 8, 7, 8, 4, 1, 5 and 1 faults in the program.

### Tenth round: files made to do harm

Thirteen findings in the program and one gap in the README. Each of the thirteen has a test that fails with the code of the ninth round, most of them in `tests/hostile.cpp`.

One is a crash. When a function writes CPU information to an address 1 MB or more away from an argument, the program read outside of a table and could stop with a memory error, and then the whole run has no report. Of 16,281 small programs put together at random, 46 made it crash. Such an address does not count as a place behind the argument any more.

In the other twelve a small file, or many files, took minutes or gigabytes, because work was repeated for each use of the same thing:

| File | Before | Now |
|---|---|---|
| Unwind table with 87,000 entries that all name the same code, 2 MB | 62 s | 0.6 s |
| 3,000 sections that show the same bytes, 0.8 MB | more than 5.7 GB of memory | "not checked", 0.2 GB |
| 14,000 jumps that share a table, 0.4 MB | 19 s | "not checked", 1.5 s |
| 10,000 functions with AVX in a chain of calls, 0.1 MB | 27 s and 1.6 GB, for paths with up to 10,000 steps | 6 s and 0.1 GB, paths end after 200 steps |
| 20,000 calls with one list of initialisers, 0.6 MB | 15 s and 2 GB | 0.1 s |
| 100,000 places on the stack and as many calls that get an address there, 2 MB | more than 90 s | 0.9 s |
| 100,000 calls of `IsProcessorFeaturePresent` in a row, 1.1 MB | more than 60 s | 0.6 s |
| 100,000 calls of a function that writes to 4,000 places of its caller, 1.2 MB | more than 60 s | "not checked", 1.6 s |
| 20,000 branches in front of calls of one function, 0.3 MB; four times the time for twice as many | 9 s | 0.7 s. After a limit the report names no more branches, and a note says so. |
| 26,000 sections and code that reads one after the other, 9 MB | 10 s | 0.5 s |
| 32-bit: 12,000 calls of a function with 14,000 blocks, 0.1 MB | 4 s | 0.1 s |
| `--old` with 20,000 files on each side | 65 s | 1.3 s |

The README did not name Key Locker, LWP, MONITORX, TPAUSE and RDFSBASE among the instructions that are not noticed.

The files are 4,229 different Windows files, most of them from places that no round had used: the NDK, the build tools and the emulator of Android, Corretto and Zulu, CMake 2.8 to 4.5, LLVM 3.9 and 9, R, W32TeX, PyPy, Dart, FFmpeg, GStreamer, SWI-Prolog, Terraform, Consul, Vagrant, the AWS command line, SDL, Arduino, and 60 Python packages with much vector code, among them MKL, IPP, OpenVINO, PyTorch and TensorFlow. Nothing downloaded was run. 4,228 of them went through the whole report with `--x86` and `--all`, before and after the changes, and the reports are the same line by line. The last one, 989 MB, ran out of memory on a machine with 8 GB, before and after. The longest path in these reports has fewer than 70 steps. The limits for work were measured on the same files: none used more than a third of one.

840 damaged copies of fourteen programs, ten of them small versions of the files in the table, and 40,159 programs put together at random ran under the address and undefined behaviour sanitizers, the damaged ones with and without `--x86`. The crash came from there. After the fix there was none. 16,235 random programs that did not crash the old code have the same report as before.

No alarm rule changed. The round was not clean. The ten rounds found 7, 9, 8, 7, 8, 4, 1, 5, 1 and 13 faults in the program.

### Eleventh round: work that grows with the square, and memory that nobody had set

Twelve findings in the program. Each has a test that fails with the code of the tenth round, eleven in `tests/hostile.cpp` and one in `tests/basic.cpp`.

One could change a report. The end of a function started as whatever was in memory before, because its variable had no first value. Then a jump to another function could count as a jump inside of the same one, and CPU information was followed the wrong way. A build with the address sanitizer named another branch as the check in 48 of 80,000 programs put together at random. The optimised Linux build gave the right result in all of them. The released Windows program could not be compared. 500 real files have the same report from an unoptimised build of the old code and from the new one.

In the other eleven a small file took too long or too much memory:

| File | Before | Now |
|---|---|---|
| 1,100,000 functions of one byte and 40,000 sections, 13 MB | 43 s | 4 s |
| 50,000 calls of a function and then a conditional jump there, 0.3 MB; 200,000 took more than 45 s | 6 s | 0.2 s for 200,000 |
| 200,000 functions behind one check, 4 MB | 16 s | 1.6 s |
| Calls that get the address of CPU information, 0.1 MB | more than 45 s | "not checked", 3 s |
| 60,000 functions behind a path of 200 names with 299 letters, 1.3 MB | more than 6 GB of memory | 0.5 GB, after 200 MB the other paths are cut short |
| 20,000 functions behind a path of 10,000 steps, 0.6 MB | 26 s | about 1 s, the check is looked for on the last 200 steps |
| Sections that show the same bytes hundreds of times, 2 MB | more than 6 GB of memory, or more than 45 s | "not checked" at once |
| A program for the firmware with 26,000 sections, two of them at one address, 2 MB | 4 s, more with more code | "damaged" |
| A table of relocations that claims 4 GB, 0.2 MB | 5 s | at once |
| 32-bit: 300,000 functions that nothing calls and one address behind them, 0.6 MB | 12 s | 1 s |
| 32-bit: 60,000 addresses between bytes that are no code, 1 MB | more than 45 s | at once |

What is left is limited but not fast: programs made by the second generator below still kept it busy for up to 27 seconds.

The Action was used from another repository for the first time, [rsOldCpu-example](https://github.com/Revengesuzuki/rsOldCpu-example), on a standard Windows runner of GitHub (36 seconds). It passed a program and a library, refused the same program built with `/arch:AVX2`, and passed that one with `old`. In the first run the program had "avx2" in its name and was only mentioned, as rule 14 says.

The files are 2,436 different Windows files from places that no round had used, or other files from places used before: packages of npm with native parts (bundlers, database engines, sharp, robotjs, onnxruntime) and of PyPI, libraries inside of Java packages (JavaCPP, LWJGL, RocksDB, zstd), MinGW packages of openSUSE for 32 and 64 bits, packages of MSYS2 for Clang, the virtual machine of Pharo, NASM, Miniconda and the D compiler. Nothing downloaded was run. All of them went through the whole report with `--x86` and `--all`, before and after the changes, and the reports are the same line by line. The largest has 406 MB. None of the 400 slowest files used more than a third of a limit for work.

The new generator makes 64-bit and 32-bit programs with chained unwind entries, TLS callbacks, exports, imports, delayed imports, relocations, jump tables, .NET headers and the message of Go programs, and damages a quarter of them. 80,000 of its programs ran under the address and undefined behaviour sanitizers without a crash, 40,000 of them with the final code. The reports of 140,000 are the same before and after the changes. 1,000 damaged copies of 40 real files ran there too, with and without `--x86`. A second one repeats a few instructions 30,000 or 60,000 times and measures the time. It found the 10,000 steps in the table and showed what is left.

No alarm rule changed. The round was not clean. The eleven rounds found 7, 9, 8, 7, 8, 4, 1, 5, 1, 13 and 12 faults in the program.

### Twelfth round: the same report from every build, and tables that many jumps share

One finding in the program, with a test in `tests/hostile.cpp` that fails with the code of the eleventh round. In a 32-bit file with `--x86`, 60,000 jumps that all name one table with 60,000 places (0.9 MB) took more than 45 seconds, because the table was read again for each jump. It is read once now, and the file takes 0.7 seconds.

The round began with the finding about memory that nobody had set. The program was built by GCC with every variable without a first value set to a pattern, by GCC with all of them set to 0, by GCC as usual and by Clang. All four give the same report for 60,000 random programs, and the first three give the same one for 260 real files, with one and with 32 jobs. A build with the thread sanitizer checked 60 files with 8 jobs and found nothing. The Windows job passes with the code of the eleventh round.

The command line was tried with empty and missing values, pipes, links that point at themselves, names that are no UTF-8, a file given twice and `--old` with folders on either side. Every answer and exit code was as described in the README.

The files are 1,575 different Windows files: native parts of 70 NuGet packages (Chromium, V8, Chakra, Hermes, PDFium, SQLite, MKL, IPP, OR-Tools, camera and speech libraries, debuggers of Microsoft), two versions of Godot, Thunderbird 60 and 140, SeaMonkey, GIMP 3 and Node.js 22. Nothing was run. 1,572 of them went through the whole report with `--x86` and `--all`, and the reports are the same as those of 0.1.8 line by line. Three larger than 120 MB were left out. None was called damaged.

More than 1,000 further files that repeat a few instructions 20,000 or 100,000 times took 26 seconds at most.

No alarm rule changed. The round was not clean. The twelve rounds found 7, 9, 8, 7, 8, 4, 1, 5, 1, 13, 12 and 1 faults in the program.

### Thirteenth round: more files made to do harm, and what reaches a console or GitHub

Eight findings in the program and three in the action. Each of the first six has a test in `tests/hostile.cpp` that fails with the code of the twelfth round, the eighth one in `tests/CMakeLists.txt` and `tests/basic.cpp`.

| Finding | Before | Now |
|---|---|---|
| One block with 60,000 questions to Windows about the processor, 0.4 MB | 10 s, 150,000 took more than 100 s | "not checked", 1 s |
| 20,000 calls in a loop that pass on 128 places with CPU information, 0.1 MB | 12 s | 0.7 s |
| 50,000 functions that get the addresses of such places, 0.9 MB; 200,000 took 5 GB | 1.2 GB, 12 s | "not checked", 0.9 GB, 3 s |
| Imports or exports that all have one long name, 8 MB; 40 MB took 3 GB | 0.6 GB | "not checked" after 100 MB of names |
| A list of start-up code with 1,000 pointers into one function, 0.2 MB | 70 s, 4.7 GB | "not checked", 0.7 s |
| A section that says it lies 4 GB into the file, in a file with a hole of that size | 4.5 GB, 5 s | "damaged" at once |
| A Windows console showed names with letters outside of ASCII as other letters | "Ä±ÅŸÄ±k" | "ışık". Tried in a console of Wine, before and after. A file or a pipe gets the same bytes as before. |
| A file name could read like a command of GitHub in the log | printed as it is | `./` in front of it, or a `?` in it |

In the action, a line of `path` that starts with a dash was read as an option, a name in the report could end the block of text on the summary page, and the download started in the folder of the project. The last one was not shown to do harm, it is a precaution.

The files are native parts of 850 packages: 315 of the most used packages of Chocolatey, 281 of the PowerShell Gallery, 194 of PyPI and 54 of Unity, and FreeBASIC, AutoHotkey, AutoIt, Strawberry Perl and Kotlin/Native. They hold 9,452 different Windows files. Nothing was run. 9,441 of them went through the whole report with `--x86` and `--all`, 4,289 before the release of 0.1.9 and the others behind it, and the reports are the same as those of the twelfth round line by line. 11 files larger than 120 MB were left out.

30,000 programs of the generator have the same report before and after the changes, and 6,000 more from five builds: GCC, GCC with memory set to a pattern and to 0, and Clang. 5,000 ran under the sanitizers without a crash. Of more than 2,900 files that repeat a few instructions 40,000 times the slowest took 29 seconds.

No alarm rule changed. The round was not clean.

### Does it leave a project as it is?

Asked for on 31 December and tried with the code of 0.1.9.

| Tried | Where | Result |
|---|---|---|
| Names, content, access rights and times of a project with its `.git`, the home folder and a folder behind a link, before and after a check | Linux and Windows | The same |
| The same with a project that cannot be written, as another user | Linux | The same |
| Stopped in the middle in four ways | Linux; one way on Windows | No process is left and nothing has changed |
| Programs named like `sha256sum`, `gh`, `sed` or `rsoldcpu.exe` and libraries like `version.dll` in the project | Linux and Windows | None is run |
| Which programs it starts and which addresses it opens | Linux, with `strace` | None, and it opens files for reading only |
| The libraries of the Windows program | Windows | KERNEL32 only, so it has nothing to open a connection with |
| A path with spaces and one with letters outside of ASCII | Windows | Checked |
| Quotes, `$(...)`, backquotes, line breaks and options in each input of the action | Linux, with a stand-in for `gh` | Refused as an unknown processor or file, nothing is run |
| A download that fails or has the wrong hash | Linux, with a stand-in | Exit code 2, the program is not started |

The action writes `rsoldcpu-VERSION` into the temporary folder of the runner, with the program and the report, and the report onto the summary page. The one program that it downloads is that of its own release. It needs `contents: read` and nothing else.

Not tried: Windows on ARM, runners outside of GitHub, and a disk that fails while the action writes its report.

### Version 1.0.0: where the code comes from

`src/symbols.cpp` reads the `.pdb` file of a program, or else the table of symbols that MinGW and Go leave in it. The analysis does not look at the names, so no result can change through them.

Small decisions:

- Only the name of the `.pdb` file counts, not the folder that stands in the program. That folder can be a share on another computer, and opening it would send the name of the user there.
- The number of the build has to be the same, and so has the count of links behind it.
- Of functions that the linker has folded into one, the first one is named.
- Go has no source files in its table, so the package is named, from the name of the function.
- Clang writes the name of the source file behind its functions and GCC in front of them. The first version of the code gave Clang's functions the file in front, and the known answers showed it.

How it was tried:

| What | Against | Result |
|---|---|---|
| Source file and line of 3,193 functions in 26 programs with the `.pdb` files of their makers | `llvm-symbolizer` | The same. Most of these files have no lines, then both say so. |
| 400 functions of Node.js 22, all with lines | `llvm-symbolizer` | 384 the same. The other 16 are in the right library: functions folded into one, and two lines at one place. |
| 7,477 names in 25 MinGW and Go programs | `objdump` | The same |
| Source files of 5,816 functions of an OpenBLAS library | the table itself | The same |
| The test programs from Visual C++ (64 and 32 bits), GCC, and Clang with both kinds of debug information | known answers | Name and file are right, and the line where there is one |
| About 11,000 damaged files with debug information, under the sanitizers | | No crash, 14 seconds at most |
| 2,344 real files with `--x86` and `--all` | the code of 0.1.9 | No other result, except for the one below |

One finding on the way. A jump table that was read past its end could start like an instruction of APX, and then a program without APX was "undecided", with a wrong note. The 64-bit `python312.dll` of Python 3.12.8 was one, and so were two of the 9,452 files of the thirteenth round. Such places count no longer when they are behind instructions that only tables have, or in the middle of another instruction. Two tests in `tests/basic.cpp` fail with 0.1.9.

The checks of "Does it leave a project as it is?" were repeated with this version, on Linux and in the Windows job, with a `.pdb` file in the project. Nothing changed, and no program and no address was opened.

A program built by Rust for Visual C++ was tried later, with 2.0.0: of 319 functions 310 have the same source file and line as `llvm-symbolizer` says, or none in both. The other 9 are places where code was put into another function, and there are two lines for one address.

Not tried: `.pdb` files of Visual C++ before version 7, which are "in a form that is not read", and `/DEBUG:FASTLINK`.

### Version 2.0.0: packages

`src/package.cpp` lists the files of a package and unpacks one when it is read, `src/inflate.cpp` does the unpacking. Both are written for this project, so there is no new library. Everything stays in memory.

Small decisions:

- A package is known by the ending of its name, and its kind by its content.
- The names of two releases differ in the package and often in one folder that holds everything, so both are left out when the package itself is named.
- The names of packages count for "named after a processor" as those of folders do, except for `_v2`, `_v3` and `_v4`: `app_v2.zip` is the second version of something.
- Kinds that cannot be read are listed as "not checked" and not passed over, also in a folder. An empty `.whl` in a package is passed over, because SciPy has one.
- A package may unpack 2 GB and 50 times its size, and each name in it counts as 10 KB. What packages take in memory may be 2 GB at a time. In a folder one package is opened after the other, and each one goes when its last program has been checked.

How it was tried:

| What | Against | Result |
|---|---|---|
| 1,070 packages of NuGet, PyPI, npm, Open VSX, Chocolatey, the PowerShell Gallery, RubyGems, crates.io and Maven Central, with 6,260 Windows files | the same packages unpacked with 7-Zip and tar, by the code of 1.0.0 | The same reports line by line, apart from the lines for kinds that are not read |
| Names, sizes and content of all 169,000 files in these packages | the modules `zipfile` and `tarfile` of Python | The same |
| 460,000 streams made by zlib with all its settings, 136,000 of them damaged | zlib | The same bytes, the same end, and the same ones refused |
| 35,000 damaged packages under the sanitizers | | A read of 0 bytes into a null pointer, fixed. No crash, half a second at most |
| Small packages with far more in them: 5,000 programs of 1.4 GB in 1.6 MB, a million names in 0.5 MB, packages in packages of 8 KB with 100 million files | | 7 seconds and 1.5 GB of memory at most, and "not checked" |
| 20,000 times the same program in 1.2 MB | | 28 seconds. Files that are slow by themselves take their time for each copy, and there is no limit on that. |
| The Windows program with the packages of `tests/packages.cpp` and three real ones | Wine, against Linux | The same reports |
| A `.zip` that PowerShell made and a `.tar.gz` from the `tar` of Windows | the files in them, in the Windows job | The same reports |
| "Does it leave a project as it is?" with packages in the project, complete and stopped in the middle | Linux and Windows | Nothing has changed, no file was opened for writing, no program was started |

Findings on the way, all in code that no release has: `.tar` files with links that have a size, with long lists of holes, with sizes in front of the head or with checksums of old programs were "damaged", a `.zip` with something between its list and its end was as well, all packages of a folder were in memory at once, so some of the last ones were "too large", a package without programs could take the place of the file in front of it in the list, and a name that is not UTF-8 would have stopped the Windows program. `tests/packages.cpp` has all of these but the one about memory, and the program ran under the thread sanitizer with six threads.

A `.zip` of 4.5 GB was tried for 3.1.0, and both programs in it were found, one in front of 4.5 GB of other data and one behind.

### Version 3.0.0: run as on an old processor

`src/pretend.cpp` knows the answers of an old processor and the places in a program, `src/run.cpp` starts the program and watches it with the functions that Windows has for debuggers. No driver, no other program, and still only KERNEL32.

Other ways that were thought of: stepping through the program one instruction at a time finds everything, but a program that starts in a second would take hours. An emulator would be a large library. So the program runs at full speed, and has breakpoints at each instruction that the old processor lacks and at each place where it asks for the processor, as far as `check` finds them.

Small decisions:

- The answers list only sets that are known, and leave out all others, because every generation brings new ones.
- The maker of the processor stays that of this computer, and the model is one that fits to the sets. Programs that choose by the model alone would go wrong otherwise.
- `IsProcessorFeaturePresent` and `GetEnabledXStateFeatures` are answered at their first instruction.
- With `--all` a function is listed once, with the first place that was reached.
- The files of Windows are not watched. They choose by the real processor, and on an old one they would choose something else.

Tried so far, in Wine on Linux:

| What | Result |
|---|---|
| `tests/fixture/runs.cpp`: all ways to ask, 16 threads at one place, a program that starts another one, own breakpoints and faults, arguments with quotes and spaces | As expected, 285 runs without a difference |
| A Go program with SHA-256, SHA-512, AES, CRC-32 and large numbers in 8 threads, as `nehalem`, `haswell` and `x86-64` | The same output as without `run`, nothing newer reached |
| A Rust program that asks for AVX2, and one that does not | Finished, and stopped at the right function |
| This program itself, checking a file | Finished |

On Windows, with programs from Visual C++ and their `.pdb` files, the tests `run_*` give the right function, line and calls. The first run there had one finding: Visual C++ splits a function into parts with entries of their own in the unwind table, so the second part was listed as another function without a name. Now a part leads to its function.

1,400 damaged programs went through `Module` and `callerOf` under the sanitizers, with 5.3 million steps back through made-up calls. No crash.

#### First round over the code of 2.0.0 and 3.0.0

Twelve findings, so it does not count as a clean one. Only the last one is in a released version.

| Finding | Shown by |
|---|---|
| The program needed USER32 as well | the Windows job, which failed on it |
| CPUID also says on which processor of the computer it runs, and the answer was that of the processor this program happened to run on. A program that looks for the cores could count one of them twice. | `runs_pinned`, wrong in 3 of 5 runs before |
| A library that the program replaces by another file with the same name, and loads again, was taken for the first one | `runs_swap`, which ran to its end before |
| With `--all` a function was listed once for each process | `runs_both` |
| A folder for `--symbols` that does not exist was passed over, and `run --help` was an unknown option | `run_symbols`, `help_run` |
| A jump table that was read too far can lead into the middle of an instruction. `check` leaves out what is read in two ways, but the right way is not always found, and then a breakpoint would have changed an instruction of the program. Now such a place has to be at the beginning of an instruction when the code is read from its first byte on too. | a test in `tests/hostile.cpp`. Of 3,260,482 places in 245 files from packages, compared with `llvm-objdump`, 3 were wrong, all in one library, and exactly those 3 are left out now. |
| The functions of Windows that tell about the processor went back to their caller by moving the stack. A shadow stack does not notice that, and then ends the program at the next return. They go through a RET instruction now. | No test failed, because this was never tried without the change. The tests `guarded_*` pass on a computer that has shadow stacks. |
| At a stop the thread was let go in the middle of the instruction, with nothing but the end of the program coming to stop it. Now it stays at the breakpoint until its process has ended, and this program waits for that. | read, not shown |
| A breakpoint that could not be set was passed over in silence. A note says so now. | read, not shown |
| A copy of a library of Windows in another version would have got breakpoints at the wrong places. Its code is compared first. | read, not shown. `runs_copy` tries a copy of the same version. |
| `RtlGetEnabledExtendedFeatures` was answered without looking at the parts that it was asked for | read, not shown |
| `check` stopped with exit code 2 at a folder that has a file with half a letter in its name, which Windows allows | the Windows job, which failed on it |

What stood on the list before 3.0.0:

- A library that is loaded, given back and loaded again 20 times, with other memory in its place now and then: right, in `runs_library`.
- Control Flow Guard and shadow stacks: the test program is built a second time with both. The job says that its computer has shadow stacks, and that Windows checks there where a thread is sent.
- A program that ends itself in the middle, while 8 threads ask for the processor, in two ways: right.
- The way back through the calls: `tests/unwind.cpp` gives `callerOf` and `RtlVirtualUnwind` the same made-up registers and stack behind each call of `kernel32`, `kernelbase`, `ntdll`, `user32`, `ucrtbase`, `combase`, `msvcrt` and itself. That is more than 100,000 places on Windows, among them functions with chained entries and with frame pointers, and none differs. Where a function ends the two follow different ways, so there only the stack and the place count, and functions with a frame pointer are left out.
- "Unhandled page fault" in Wine: it did not come back in 2,800 runs of the code from then, nor in 1,200 with 12 at a time. The eighth finding could be the reason. That is a guess.
- `run` stopped in the middle, in the Windows job and in Wine: no program is left, and no file has changed.

Where `check` finds the `pow()` of the Microsoft runtime, which uses AVX for one special number only, `run` does not watch that place either.

After the changes 3,600 runs in Wine, 12 at a time, gave what was expected. The Go and Rust programs did as well.

The first two sets of packages, 408 of them today, were compared again after the last change to the memory of 2.0.0: the same reports as for their unpacked files, line by line.

#### Second to fifth round

| Round | What was tried | Findings |
|---|---|---|
| 2 | The code of both versions read again. A Rust program that this project put together from 16 libraries with code for several processors, among them hashes, ciphers, compression, regular expressions and SQLite, as 17 processors: the same output as without `run`. As `x86-64` it stopped at an SSE3 instruction, which Rust takes for granted on Windows. Built for Haswell it stopped at the start as `nehalem`, and with `--all` it gave the same output and a list of 258 functions. A C++ program with exceptions, `longjmp` and threads, from GCC and Clang. 6,000 damaged packages and 1,400 damaged programs under the sanitizers, the thread sanitizer with six threads, and 883,728 places in 106 more files against `llvm-objdump`. | None |
| 3 | Programs that list all sets they find, as each of the 32 processors that `rsoldcpu cpus` knows | One: XGETBV was answered with what a function of Windows says. In Wine that one leaves out AVX-512, so programs did not see it on processors that have it. Now it is what XGETBV says on this computer. |
| 4 | The same again, now with every set as in the list. Eleven kinds of programs that crash, run out of stack, start others suspended, detached, in a console of their own or in a job, or leave them behind. Paths with spaces, other letters, both kinds of slashes and more than 260 characters, missing programs and options, input from a pipe. The Windows job. | None. A program behind a path of more than 260 characters is not started, with a message. |
| 5 | The program built with checks of the standard library and for undefined behaviour, with all test programs. Six threads that load and give back copies of a library at the same time. 1,400 runs, 12 at a time. The check that a project stays as it is, on Linux, and on Windows in the job. | None |

`check` was compared with 2.0.0 again: 2,898 files with `--all --x86`, 1,740 files with `--cpu nehalem --strict --x86` and 353 files in the packages of a third set, with the same reports line by line.

Not tried: Windows on ARM, `run` with drivers, and with programs that look for debuggers. The Windows job prints that it runs as an administrator, so `run` was tried with those rights.

### Version 3.1.0: what was left to correct

Decided on 1 January 2027: all known faults are corrected in one version, nothing new is added, and then the project is finished. There were no open issues. The list came from the README, "Other known gaps" above, the notes of the rounds and one more reading of the whole source.

| Fault | Shown by |
|---|---|
| A switch of one or two bytes was read as four (rule 7), and one of eight bytes as well | `tests/hostile.cpp`, fails with 3.0.0 |
| `ExIsProcessorFeaturePresent` and two more names for the same questions were unknown (rule 10) | `tests/hostile.cpp`, fails with 3.0.0 |
| `run` did not watch `pow()` of the Microsoft runtime and code that something else was read over | `tests/hostile.cpp` for the second, fails with 3.0.0. `pow()` takes the same way and has no test of its own. |
| `run` answered XGETBV on processors that do not have it | `runs_xgetbv`. The old test program did this itself. |
| `run` said that Goldmont and Tremont have no XSAVE | `tests/pretend.cpp` |
| `run` did not start programs behind a long path | the Windows job. In Wine it still does not work, because Wine has the limit. |
| "used nothing that nehalem lacks" after an illegal instruction | `runs_illegal` |
| "places cannot be watched" for a program that another one ends while it starts | seen in the fourth round, gone in 7 runs |
| A `.zip` in several parts was "damaged" | `tests/packages.cpp` |
| The action took `strict: True` for false | read |
| "1 files", "1 functions" | `packed_alone` |

Rules 7 and 10 had been frozen. These two places did not do what the rules mean, so they count as faults and not as new rules. They change no line of the reports on 419 packages (`--all --x86`), another 140 (`--all --x86`) and 245 single files (`--all --strict --cpu nehalem`), compared with 3.0.0. A fourth comparison, with 268 packages, ran out of memory and was not repeated.

Also tried after the changes: 3,000 damaged packages and 700 damaged programs under the sanitizers, 800 runs in Wine with 12 at a time, the program from 16 libraries as 8 processors, and the check that a project stays as it is.

Still limits, because they would need new abilities or other rules: code that only runs after an exception in programs from GCC, Clang and Rust; tables of one or two bytes from old compilers of Intel; function pointers inside of a code section; functions without an entry in any table in programs linked with `/FIXED`; entries of the unwind table that lie inside of each other. The Visual C++ job prints 74 warnings about shorter numbers in the older files. They were not gone through one by one.

### Speed

`perf` showed two causes. The search for blocks behind a check began anew for each block, and names of called functions were looked up at every call. Now a block that is settled ends the search, and the names are kept. No result changes: apart from the texts in the table above the reports on the 2,066 files and on 150 packages of the fifth measurement are the same, line by line.

| File | 0.1.2 | 0.1.3 |
|---|---|---|
| Program, 31 MB | 49 s | 25 s |
| Video library, 8 MB, the slowest in the runs with damaged files | 14 s | 6 s |
| Library, 290 MB | 133 s | 85 s |

3,000 more damaged copies ran under the sanitizers without a crash.

## First version (by 10 January)

    rsoldcpu check app.exe plugin.dll --cpu nehalem
    rsoldcpu check new/ --cpu x86-64-v2 --old previous/

1. Read x64 PE files. Report 32-bit, ARM64 and .NET-only files as "not checked".
2. Take function limits from `.pdata`, exports and call targets, so no PDB is needed. Print how much code was decoded.
3. Give each function one result: `no check found`, `check found`, `undecided`, `no caller found`. The alarm rules are those in [docs/rules.md](docs/rules.md).
   Modules named after a CPU level can be allowed by name, because their loader does the check.
4. Attach evidence: address, instruction, instruction set, call path from start-up, and the check that was found.
5. Know real processors, AMD included, and x86-64-v1 to v4.
6. Treat TZCNT as harmless, since old CPUs run it as BSF without a fault, but report LZCNT separately, since old CPUs run it as BSR and return a different number.
7. With `--old`, mark what the last release did not have.
8. Exit codes: 0 nothing found, 1 problem found, 2 could not check. `undecided` is always printed and never called a pass.
9. GitHub Action that runs the same command.

C++20, CMake, GPL-3.0-or-later. Zydis and Zycore (MIT) are the only dependencies.

### State on 26 December

All nine points are written and released as 0.1.0. Compared with the frozen trial on all 7,353 files of the fourth set, the program gives the same verdict on every x64 file it checks. 2,287 files are reported as "not checked": 32-bit, ARM64 and .NET. The trial had counted some of the .NET files as x64 files with nothing newer or without a caller.

Small decisions:

- The default oldest processor is `windows10` (SSE3 and CMPXCHG16B), the setting of all measurements.
- With `--old`, only instruction sets that the old file did not already use without a check count as problems. Function by function would mark every recompiled function as new.
- Files named after a CPU level are mentioned and do not fail, unless `--strict` is given.
- Skipped files do not change the exit code. A damaged file gives 2.
- Precompiled .NET code (ReadyToRun) is not checked, because the .NET runtime looks at the processor before it uses that code.
- Both wrong alarms of the fourth set are known-answer cases now, with the wrong answer written down as known. The test programs rebuild their causes: a table that nothing reads, and a table picked by an option that nothing sets.
- The action downloads `rsoldcpu.exe` from the release with the same version and stops if its SHA-256 is not the one in `action.yml`. It runs on Windows runners only, because only a Windows program is released.
- The program is built once, in the Windows job. The release job attaches that file and does not build a second one, so the released file is the tested one. It stops when the sources have changed since that build or when the version in `CMakeLists.txt` is not that of the tag.
- The hash has to be in `action.yml` before the release exists. So the order is: Windows job, copy the hash it prints, commit, publish the release. The release job then runs the action on test programs with known answers.

Known answers pass with MinGW-w64. With Clang at -O3 one of the thirteen answers is weaker, "undecided" for a switch that is only set behind a check. With MSVC all of them pass too, in the Windows job that is started by hand (about 2 minutes). There the program also checks itself and raises no alarm. Damaged input: 1,500 changed copies of one program under the address and undefined behaviour sanitizers, no crash and no hang. That run found an endless loop on damaged section sizes, now fixed. After the fix the comparison with the trial was repeated on the extension batch only (1,925 files), again without a difference.

The action was run on GitHub by the job of release 0.1.0 (36 seconds). It passed a clean program, failed on the test program with unchecked AVX2 code, and passed the same program again with `old` set. Not tried: Windows runners outside GitHub.

Release 0.1.1 has the fix for tangled files, the branches named for undecided results and the fix for damaged export tables. Its Windows build took 1 minute 39 seconds and all known answers pass with MSVC. `upload-artifact` v7 works there, and the release job downloaded its file and ran the action on it.

Release 0.1.2 has the fixes in "Damaged and unusual files" and the option `--x86`. All known answers pass with Visual C++, as x64 and as 32-bit programs, and the program finds a file behind a path of more than 300 characters (3 minutes 50 seconds for the whole Windows job).

Release 0.1.3 has the fixes and the speed of "Final audit". All known answers pass with Visual C++, as x64 and as 32-bit programs (2 minutes 19 seconds for the Windows job).

Release 0.1.4 has the fixes of the second round in "Final audit". All known answers and the tests for `--old` pass with Visual C++, as x64 and as 32-bit programs (2 minutes 20 seconds for the Windows job). The release job ran the released program through the action on the test programs (41 seconds).

Release 0.1.5 has the fixes of the third round. All known answers and the tests for damaged input pass with Visual C++, as x64 and as 32-bit programs (2 minutes 27 seconds for the Windows job). The tests for links and for a full disk run on Linux only.

Release 0.1.6 has the fixes of the fourth round. All known answers and the new tests pass with Visual C++, as x64 and as 32-bit programs, among them the one for a junction (2 minutes 23 seconds for the Windows job).

Release 0.1.7 has the fixes of the fifth to the eighth round. All known answers and the new tests pass with Visual C++, as x64 and as 32-bit programs (1 minute 34 seconds for the Windows job on 31 December).

Release 0.1.8 has the fixes of the ninth and the tenth round. All known answers and the new tests pass with Visual C++, as x64 and as 32-bit programs (3 minutes 25 seconds for the Windows job). The release job also runs the commands of the README with the released program. The test with 8,000 files on each side runs on Linux only.

Release 0.1.9 has the fixes of the eleventh to the thirteenth round. All known answers and the new tests pass with Visual C++, as x64 and as 32-bit programs (3 minutes 55 seconds for the Windows job), and the job now checks that a project stays as it is.

Release 1.0.0 has the names and origins. All known answers pass with Visual C++, as x64 and as 32-bit programs, with their `.pdb` files (4 minutes 23 seconds for the Windows job).

The sources are formatted with clang-format 18 and the settings in `.clang-format`.

32-bit files missed their pass mark on 27 December and stay "not checked", see "32-bit files".

## Dates

| Until | Work |
|---|---|
| 26 Dec | Fourth set measured and read: passed |
| 7 Jan | PE reader, decoder, function limits, CPU table, tests with known answers from MSVC, Clang and MinGW |
| 9 Jan | Check detection, call paths, function pointers, MinGW start-up code |
| 10 Jan | Release comparison, exit codes, Action, first working version: done on 26 December |
| 31 Dec | Bug fixes of three audit rounds: 0.1.9 |
| 31 Dec | Names and origins: 1.0.0 |
| 31 Dec | Packages: 2.0.0 |
| 31 Dec | Run as on an old processor: 3.0.0 |
| 1 Jan | Corrections: 3.1.0. The project is finished. |

## Versions 1.0.0 to 3.0.0

Decided on 31 December. Each of these versions brings one large new thing that somebody who uses the program notices. Fixes, audits and texts get small numbers. A version is released when its tests, a clean audit of the new code and the check that a project stays as it is have passed. The rules for alarms stay frozen in all three.

| Version | What is new | Why |
|---|---|---|
| 1.0.0 | The report says where the code comes from: function, source line, object file and library, read from the `.pdb` file or the symbols of MinGW | "function 1480" does not say what to change. In most projects the newer code comes from a library that somebody else built, and its name is the answer. |
| 2.0.0 | Looks into packages: `.zip` and the formats built on it, such as `.nupkg`, `.whl` and `.vsix` | What people download is a package, and today it has to be unpacked first |
| 3.0.0 | Runs a program as if the processor were an old one and stops at the first instruction that one lacks | A quarter to a third of the files with newer instructions stay undecided. This settles the paths that a test run reaches. |

The first version is good enough when it gives the same results as the trial on the measured files and all known-answer tests pass.

Tests run locally first. GitHub Actions gets one short Windows job, started by hand or for a release, and no macOS job.

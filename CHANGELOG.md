# Changelog

The findings behind each version, with the files they were tested on, are in [PLAN.md](PLAN.md).

## 3.1.0 (1 January 2027)

Fixes only. This is the last version with changes that were planned.

- A driver that asks Windows about the processor with `ExIsProcessorFeaturePresent` no longer gets a wrong alarm. The names `RtlIsProcessorFeaturePresent` and `RtlGetEnabledExtendedFeatures` are known as well.
- Code behind a switch of one, two or eight bytes that nothing writes is judged by the whole value of the switch and nothing else. Before, code that always runs could come out as "check found", and the other way round.
- `run` stops a program that uses XGETBV on a processor without it. Before, such a program passed.
- `run` also stops in code that `check` leaves out: where two readings of the same bytes disagree, and in `pow()` of the Microsoft runtime.
- `run` as Goldmont or Tremont says that there is XSAVE, as those processors do.
- `run` starts programs behind a path of more than 260 characters.
- `run` says so when a program ends with an illegal instruction that the report does not know, and no longer says that places cannot be watched when a program has just been ended.
- A `.zip` in several parts is "not checked" and no longer "damaged".
- The action refuses a value for `strict` that is neither true nor false, and takes `True` and `TRUE`. Before, these turned it off without a word.
- "1 file" and "1 function" instead of "1 files" and "1 functions".

## 3.0.0 (31 December 2026)

- `rsoldcpu run --cpu nehalem app.exe` starts a program that believes it is on an old processor, and says where it gets to an instruction that this one lacks: function, source line, library, and the calls that led there. With `--all` it goes on and lists every such function. Windows only, 64-bit programs.
- `check` on Windows no longer stops at a folder that has a file with half a letter (one part of a surrogate pair) in its name.

Apart from that `check` gives the same reports as before.

## 2.0.0 (31 December 2026)

- Looks into packages: `.zip` and what is built on it, such as `.nupkg`, `.whl`, `.vsix`, `.jar` and `.msix`, `.tar`, `.tar.gz`, `.gem` and `.crate`, and packages in those. They can stand wherever a file or a folder can, also after `--old`. Nothing is written to the disk.
- `rsoldcpu check app-2.1.zip --old app-2.0.zip` compares two releases as they are downloaded.

Packages in a folder were passed over until now, so a check of a folder can find more than before. A damaged one gives exit code 2. The report on a file outside of a package does not change.

## 1.0.0 (31 December 2026)

- The report says where the code comes from: name of the function, source line, object file and library. A list at the end counts the functions of each library. It reads the `.pdb` file of the program, or the symbols that MinGW and Go leave in it.
- `--symbols` and the input `symbols` of the action name a folder with the `.pdb` files.
- Programs without APX code are no longer "undecided" because of it. The 64-bit `python312.dll` was one.

No other result changes.

## 0.1.9 (31 December 2026)

Updating is recommended, above all for the GitHub Action.

- The end of a function was read from memory that nobody had set, so the check named in a report could change from one run to the next.
- More files made to keep the program busy no longer take minutes or gigabytes. Some of them are "not checked".
- A Windows console shows file names with letters such as ş or 日 as they are.
- Names of files and functions in a report cannot be taken for commands by GitHub.
- Action: a line of `path` that starts with `-` is a file, the summary page shows any report as plain text, and the download no longer starts in the folder of the project.

## 0.1.8 (31 December 2026)

- Large files with many jump tables are checked faster, one of 34 MB in 2 seconds instead of 79.
- Fixes a crash with code that writes far away from an argument.
- Files made to keep the program busy no longer take minutes or gigabytes. Some of them are "not checked".
- `--old` with thousands of files is faster.
- Paths longer than 200 steps are cut.

## 0.1.7 (31 December 2026)

- Fewer working files are called damaged: Swift programs, EFI programs, files that were stripped after signing.
- More packers are recognised, and split-off debug information in more forms.
- A program with APX instructions is "undecided", and a note says so.
- The last line of a report says how much of the code was read, also for code in no unwind table. Below 70% there is a note, and below 25% the file can be "not checked".

## 0.1.6 (27 December 2026)

- Petite and Themida are recognised as packers.
- In a folder every file that starts as a Windows program does is looked at, whatever its ending.
- Junctions to other folders are listed, and programs copied as text are damaged.
- A note names the level that a Go program asks for when it starts.

## 0.1.5 (27 December 2026)

- Empty files, files with zeros in the place of code or tables and contradicting headers are damaged.
- Links that lead nowhere or to a folder are listed.
- Exit code 2 when the report cannot be written.

## 0.1.4 (27 December 2026)

- Files that break off in the middle are damaged.
- The order of paths in a report no longer depends on the compiler.

## 0.1.3 (27 December 2026)

- About twice as fast with large files.
- `submit.exe` and `frozen3.dll` no longer count as named after a processor.

## 0.1.2 (27 December 2026)

- `--x86` checks 32-bit files.
- Packed files and ARM64EC files are "not checked".

## 0.1.1

- An undecided result names the branches that may be the check.
- Fixes for damaged export tables and for files whose functions overlap.

## 0.1.0 (26 December 2026)

- First version, with the GitHub Action.

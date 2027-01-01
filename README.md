<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/banner-light.webp"><img width="100%" src="docs/images/art/banner-dark.webp" alt="rsOldCpu. A processor with spectacles, a moustache and a walking stick."></picture>

Does your Windows release still start on the oldest processor you promise?

A build can pick up newer CPU instructions without anyone deciding it: a compiler flag, a library update, a build machine that tunes for itself. The program then dies with "illegal instruction" on older machines and works on yours. rsOldCpu reads the finished `.exe` and `.dll` files, lists functions that need a newer processor, says whether a CPU check stands in front of them and which library brought them. It looks into packages such as `.zip`, `.nupkg`, `.whl` and `.vsix` too. `check` never runs the files. `run` starts a program as if the processor were an old one, and stops where that one would.

Status: version 3.1.0 is the current release, and the program is finished. No new features are planned. What changed is in [CHANGELOG.md](CHANGELOG.md), and how it was made and tested in [PLAN.md](PLAN.md).

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/how-light.webp"><img width="100%" src="docs/images/art/how-dark.webp" alt="Three steps. Name the oldest processor you promise. The finished files are read, never run. Functions that need a newer one are listed."></picture>

## Use

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/use-light.webp"><img align="right" width="110" src="docs/images/art/use-dark.webp" alt=""></picture>

    rsoldcpu check app.exe plugin.dll --cpu nehalem
    rsoldcpu check release/ --cpu x86-64-v2 --old previous-release/
    rsoldcpu check app-2.1.zip --old app-2.0.zip
    rsoldcpu run --cpu nehalem app.exe --its-own-option
    rsoldcpu cpus

On Windows take `rsoldcpu.exe` from the releases of this repository. On other systems [build it](#build).

Example, a small test program with a library that was built for AVX2, cut to the first result:

    app.exe
      no check found  AVX, AVX2  function 1860 avx_direct
          runs at start-up
          first at 189d: vmovdqa ymm0, [0x0000000140009200]
          from libcodec.a(fast.obj), fast.cpp:3
          path: 1410 mainCRTStartup -> 1190 -> 1660 main -> 1860 avx_direct
      comes from:
          libcodec.a               AVX, AVX2: 5 without a check
      decoded 88.9% of the listed code, 138 functions, 4 with a jump table that could not be followed

    Oldest processor: windows10. 1 file: 1 with code that has no check, 0 undecided, 0 with checks only, 0 with nothing newer.

Addresses are relative to the start of the image, in hexadecimal. In a folder the program looks at files ending in `.exe`, `.dll`, `.pyd`, `.node`, `.ocx`, `.cpl`, `.scr`, `.ax`, `.drv` and `.sys`, and at every other file that starts as a Windows program does, such as a Ruby extension that ends in `.so`. A folder behind a link has to be named.

| Result | Meaning |
|---|---|
| no check found | The code needs a newer processor and nothing on the way asks for one. This is a problem. |
| undecided | Not proven either way, with the reason and up to two branches on the way that may be the check. Look at it. |
| check found | A CPU test keeps it from running on an old processor. Listed with `--all`. |
| no caller found | Nothing in the file calls it. Listed with `--all`. |

| Option | Effect |
|---|---|
| `--cpu NAME` | The oldest processor you support, from `rsoldcpu cpus`. Default is `windows10`: SSE3 and CMPXCHG16B, nothing else. |
| `--old PATH` | The previous release: a file, a folder or a package. Files are matched by path, upper and lower case count as the same. If there is one file on each side, the name may have changed. Only instruction sets that the old file did not already use without a check count as problems. |
| `--symbols PATH` | A folder with the `.pdb` files, when they are not next to the programs |
| `--all` | Lists everything. |
| `--strict` | Files named after a processor count too. Normally their loader does the check, so they are only mentioned. `codec-avx2.dll` is such a name, and so is every file or folder that ends in `_v2`, `_v3` or `_v4`. |
| `--x86` | Checks 32-bit files too. The rules for them missed their accuracy target: 5 of 34 packages with an alarm were wrong. |
| `--jobs N` | Files checked at the same time, default 2. Most files take less than a second. A 31 MB program took 25 seconds, a 290 MB library 85 seconds and 3.6 GB of memory, and one of 406 MB less than 3 minutes and 6.2 GB. |

### Packages

A package can stand wherever a file or a folder can, and packages in a folder are opened as well. The program reads `.zip` and what is built on it (`.nupkg`, `.whl`, `.vsix`, `.jar`, `.msix`, `.appx`, their bundles, `.xpi` and `.egg`), `.tar`, `.tar.gz`, `.tgz`, `.gem` and `.crate`, and packages in those, up to three deep. It unpacks them in memory and writes nothing to the disk.

- A file in a package has the name of the package in front of its own: `tools.zip/bin/app.exe`. When you name the package itself, that part is left out, and so is a folder that all programs in it share, such as `app-2.1/`. That way two releases can be compared.
- A `.pdb` file in the package counts as lying next to the program.
- `.7z`, `.rar`, `.cab`, `.msi`, `.tar.xz`, `.tar.bz2` and `.tar.zst`, files with a password, files in a `.zip` that were packed with another method than "deflate", and a `.zip` in several parts are "not checked". Unpack those first. An installer that ends in `.exe` is not opened.
- Each file can have 1.5 GB when it is unpacked, and a package 2 GB and 50 times its own size, with 10 KB counted for each name in it. What goes beyond is "not checked".

### Run it on an old processor

    rsoldcpu run --cpu nehalem app.exe one two

This starts `app.exe one two` on this computer, and the program believes that the processor is a Nehalem: CPUID, XGETBV and the functions of Windows give the answers of one. When it gets to an instruction that a Nehalem does not have, it is stopped, and the report says where:

    AVX  function 1890 avx_direct in app.exe
        at 189d: vmovdqa ymm0, [0x0000000140009200]
        from libcodec.a(fast.obj), fast.cpp:3
        called from 1660 main
        called from 1190 __tmainCRTStartup
        called from 1410 mainCRTStartup

    The program would end here on nehalem. It was stopped.

This settles an "undecided" result for the parts of the program that the run reaches, so give it a run that uses them, such as your tests. A run that reaches nothing newer says nothing about the rest.

The program really runs, with everything it does to files and to the network, and it can be stopped in the middle of that. So use it with your own programs. It needs 64-bit Windows and a 64-bit program, and the processor of this computer has to be newer than the one you name.

| Option, in front of the program | Effect |
|---|---|
| `--cpu NAME` | As with `check` |
| `--all` | Goes on, and lists each function with newer code that the run gets to |
| `--symbols PATH` | As with `check` |

| Exit code | Meaning |
|---|---|
| 0 | The program ended with exit code 0 and used nothing newer |
| 1 | It got to code that the old processor lacks |
| 2 | It ended with another exit code, or could not be started |

- Its libraries and the programs that it starts are watched too. The files of Windows are not, and neither are 32-bit programs.
- Before a file runs it is read as with `check`, which takes a minute for a very large one. Newer instructions in code that was not found then are missed. When such code may also ask for the processor, a note says so.
- The programs it starts are waited for, also after the first one has ended.
- Code that asks in other ways gets the answers of this computer: from the memory that Windows shares with every program, or through a driver. The number of the model is one that fits to the sets, the maker and the count of cores are those of this computer.
- XGETBV came with AVX, so a program that uses it on a Nehalem without a look at CPUID is stopped there as well. The report calls it XSAVE. `check` does not look for it.
- Code that the program makes while it runs, as .NET and JavaScript do, gets the right answers and is not watched.
- The watched places get a breakpoint in memory, as in a debugger. A program that looks for debuggers, or copies or compares its own code, can behave differently, and this was not tried. The file on the disk does not change.

### Which library is it?

The lines with "from" and "comes from" need the debug information of the build. The program finds it in two places:

- In the `.pdb` file with the name that the program was linked with. It has to lie next to the program or in the folder given with `--symbols`. Visual C++ writes one with `/DEBUG`, Rust does by default, and Clang does with `-gcodeview -Wl,--pdb=`. It does not have to be part of your release.
- In the program itself, when MinGW or Go built it and it was not stripped (`-s`). Then there are names of functions and source files or packages, and no lines or libraries.

Without it the report has addresses only, and a note names the missing `.pdb` file. A `.pdb` file of another build is not used. The names change no result. Code that the compiler has put into another function counts as a part of that function, and when the linker has folded functions with the same code into one, the report names one of them.

| Exit code | Meaning |
|---|---|
| 0 | No problem found. Undecided and unchecked files are printed and do not change the code, so read the summary. |
| 1 | At least one problem |
| 2 | Wrong use, a damaged or unreadable file, or nothing that could be checked |

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## In GitHub Actions

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/action-light.webp"><img align="right" width="110" src="docs/images/art/action-dark.webp" alt=""></picture>

    - uses: Revengesuzuki/rsOldCpu@v3.1.0
      with:
        path: |
          build/Release
          plugins/codec.dll
        cpu: nehalem

The step fails with the exit codes above, and the report is also on the summary page of the run. It downloads the released program and checks its SHA-256 first. It needs a Windows runner. [rsOldCpu-example](https://github.com/Revengesuzuki/rsOldCpu-example) is a small project that uses it.

| Input | Meaning |
|---|---|
| `path` | Files, folders or packages, one per line |
| `cpu` | As `--cpu`, default `windows10` |
| `old` | As `--old`. Your workflow has to fetch the previous release first. |
| `symbols` | As `--symbols` |
| `strict` | `true` for `--strict`, default `false` |

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## How far to trust it

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/measured-light.webp"><img align="right" width="110" src="docs/images/art/measured-dark.webp" alt=""></picture>

The rules were frozen and then measured on 1,459 packages that nobody had looked at before. They raised an alarm in 31 of them, and 2 of the 31 were wrong. A later measurement of 1,500 packages from other places raised an alarm in 6, and all 6 were right. That makes 2 wrong ones in 37, and with so few alarms the true share can be as high as 16%. The whole measurement, including two earlier rule sets that failed, is in [PLAN.md](PLAN.md).

- A quarter to a third of the files with newer instructions stay undecided.
- The branches named for an undecided result are a place to start reading. In 25 results that were read, 8 named the real check.
- It misses problems. "check found" was read for 30 files of an early sample, 28 were right and 2 could not be settled.
- It reads the code it can follow from the start, the exports and the unwind table. The line with "decoded" says how much of the code in the unwind table that was, or of the code sections when there is no table or a large part of them was not read. In most files it is more than 85%, and below 70% a note says so. Newer instructions in the rest are not noticed. Hand-written assembly is often in no table.
- A function that is only reached through a pointer is missed when the program has no relocation table and the function is not in the unwind table. Programs linked with `/FIXED` are like that. Tables of pointers inside of the code section, as after `/MERGE:.data=.text`, are not followed, so their functions come out as "no caller found".
- In programs from GCC, Clang and Rust, code that only runs after an exception, such as a `catch` block, belongs to that rest.
- APX instructions cannot be read. A program built with them is "undecided", and a note names APX. A single function with APX in a large program can be missed.
- A check for the wrong feature, such as testing SSE4.1 and then using AVX, counts as a check.
- AVX-512 is one group. Code for a later AVX-512 extension is not noticed when the oldest processor has any AVX-512. XOP, FMA4 and TBM are one group as well.
- RDRAND, RDSEED, VAES, VPCLMULQDQ, GFNI and AVX-VNNI are only mentioned. AMX, TSX, SHA-512, SM3, SM4, the other AVX extensions after AVX-VNNI, 3DNow!, LAHF and SAHF, RDTSCP, MOVDIRI, the XSAVE family, cache instructions such as CLWB, Key Locker, LWP, MONITORX, TPAUSE, RDFSBASE and its relatives, and system instructions such as RDPID are not noticed at all.
- TZCNT is not reported. Older processors run it as BSF, which gives another result when the input is zero.
- A file that was cut off, has empty parts or was copied as text is reported as damaged. Single changed bytes in the code are not noticed.
- A program that looks at the processor when it starts and then refuses to run counts as checked, although it does not start. For Go programs built with `GOAMD64=v2` or higher a note says so.
- Drivers and EFI programs are read like other files. None of the 208 that were tried raised an alarm, so how often one would be wrong is not known.
- An installer is checked as the program it is. What it unpacks is not looked at.
- Pentium and Celeron models often lack AVX although their family has it. Choose `nehalem` or `westmere` for those.
- 32-bit, ARM64, ARM64EC, .NET and packed files (UPX, Petite, VMProtect and others of their kind) are reported as not checked. So are files where most of the code cannot be found, which happens without a complete unwind table. Programs built with Go 1.3, 1.6, 1.8 and 1.9 and many EFI programs were like that. A few large files are not checked because their functions overlap too much, such as the compilers of GCC 16 and some programs written in OCaml. A file that was made to keep the program busy is not checked either, after a minute at most in the cases that were tried. A package can hold many of those.

The rules are described in [docs/rules.md](docs/rules.md).

## Build

CMake 3.20 or newer and a C++20 compiler. CMake downloads Zydis 4.1.1 and Zycore 1.5.2 and checks their hashes.

    cmake -S . -B build
    cmake --build build --config Release
    ctest --test-dir build -C Release

The program is `build/Release/rsoldcpu.exe` with Visual C++ and `build/rsoldcpu` on Linux. On Linux the known-answer tests need the MinGW-w64 cross compiler.

## License

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/license-light.webp"><img align="right" width="110" src="docs/images/art/license-dark.webp" alt=""></picture>

GPL-3.0-or-later, see [LICENSE](LICENSE) and [NOTICE](NOTICE). Licenses of the libraries are in [THIRD-PARTY.md](THIRD-PARTY.md).

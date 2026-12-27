<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/banner-light.webp"><img width="100%" src="docs/images/art/banner-dark.webp" alt="rsOldCpu. A processor with spectacles, a moustache and a walking stick."></picture>

Does your Windows release still start on the oldest processor you promise?

A build can pick up newer CPU instructions without anyone deciding it: a compiler flag, a library update, a build machine that tunes for itself. The program then dies with "illegal instruction" on older machines and works on yours. rsOldCpu reads the finished `.exe` and `.dll` files, lists functions that need a newer processor, and says whether a CPU check stands in front of them. It never runs the files.

Status: version 0.1.2. What comes next is in [PLAN.md](PLAN.md).

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/how-light.webp"><img width="100%" src="docs/images/art/how-dark.webp" alt="Three steps. Name the oldest processor you promise. The finished files are read, never run. Functions that need a newer one are listed."></picture>

## Use

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/use-light.webp"><img align="right" width="110" src="docs/images/art/use-dark.webp" alt=""></picture>

    rsoldcpu check app.exe plugin.dll --cpu nehalem
    rsoldcpu check release/ --cpu x86-64-v2 --old previous-release/
    rsoldcpu cpus

Example, a small test program:

    known.exe
      no check found  AVX, AVX2  function 1540
          runs at start-up
          first at 1562: vpxor xmm2, xmm2, xmm2
          path: 1410 -> 1190 -> 84e0 -> 1540

Addresses are relative to the start of the image, in hexadecimal.

| Result | Meaning |
|---|---|
| no check found | The code needs a newer processor and nothing on the way asks for one. This is a problem. |
| undecided | Not proven either way, with the reason and up to two branches on the way that may be the check. Look at it. |
| check found | A CPU test keeps it from running on an old processor. Listed with `--all`. |
| no caller found | Nothing in the file calls it. Listed with `--all`. |

| Option | Effect |
|---|---|
| `--cpu NAME` | The oldest processor you support, from `rsoldcpu cpus`. Default is `windows10`: SSE3 and CMPXCHG16B, nothing else. |
| `--old PATH` | The previous release. Files are matched by path, upper and lower case count as the same. Only instruction sets that the old file did not already use without a check count as problems. |
| `--all` | Lists everything. |
| `--strict` | Files named after a processor (`codec-avx2.dll`) count too. Normally their loader does the check, so they are only mentioned. |
| `--x86` | Checks 32-bit files too. The rules for them missed their accuracy target: 5 of 34 packages with an alarm were wrong. |
| `--jobs N` | Files checked at the same time, default 2. Most files take less than a second. A 31 MB program took 49 seconds, and a 290 MB library 133 seconds and 3.6 GB of memory. |

| Exit code | Meaning |
|---|---|
| 0 | No problem found. Undecided and unchecked files are printed and do not change the code, so read the summary. |
| 1 | At least one problem |
| 2 | Wrong use, a damaged file, or nothing that could be checked |

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## In GitHub Actions

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/action-light.webp"><img align="right" width="110" src="docs/images/art/action-dark.webp" alt=""></picture>

    - uses: Revengesuzuki/rsOldCpu@v0.1.2
      with:
        path: |
          build/Release
          plugins/codec.dll
        cpu: nehalem

The step fails with the exit codes above, and the report is also on the summary page of the run. It downloads the released program and checks its SHA-256 first. It needs a Windows runner.

| Input | Meaning |
|---|---|
| `path` | Files or folders, one per line |
| `cpu` | As `--cpu`, default `windows10` |
| `old` | As `--old`. Your workflow has to fetch the previous release first. |
| `strict` | `true` for `--strict` |

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## How far to trust it

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/measured-light.webp"><img align="right" width="110" src="docs/images/art/measured-dark.webp" alt=""></picture>

The rules were frozen and then measured on 1,459 packages that nobody had looked at before. They raised an alarm in 31 of them, and 2 of the 31 were wrong. With so few alarms the true share of wrong ones can be as high as 19%. The whole measurement, including two earlier rule sets that failed, is in [PLAN.md](PLAN.md).

- A quarter of the files with newer instructions stay undecided.
- The branches named for an undecided result are a place to start reading. In 25 results that were read, 8 named the real check.
- It misses problems. "check found" was read for 30 files of an early sample, 28 were right and 2 could not be settled.
- A check for the wrong feature, such as testing SSE4.1 and then using AVX, counts as a check.
- AVX-512 is one group. Code for a later AVX-512 extension is not noticed when the oldest processor has any AVX-512.
- RDRAND, RDSEED, VAES, VPCLMULQDQ, GFNI and AVX-VNNI are only mentioned.
- Pentium and Celeron models often lack AVX although their family has it. Choose `nehalem` or `westmere` for those.
- 32-bit, ARM64, ARM64EC, .NET and packed files (UPX) are reported as not checked. So are a few large files without an unwind table, whose functions cannot be told apart.

The rules are described in [docs/rules.md](docs/rules.md).

## Build

CMake 3.20 or newer and a C++20 compiler. CMake downloads Zydis 4.1.1 and Zycore 1.5.2 and checks their hashes.

    cmake -S . -B build
    cmake --build build --config Release
    ctest --test-dir build -C Release

On Linux the known-answer tests need the MinGW-w64 cross compiler.

## License

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/license-light.webp"><img align="right" width="110" src="docs/images/art/license-dark.webp" alt=""></picture>

GPL-3.0-or-later, see [LICENSE](LICENSE) and [NOTICE](NOTICE). Licenses of the libraries are in [THIRD-PARTY.md](THIRD-PARTY.md).

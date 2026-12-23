# Native LLVM CI

The Native CI workflow builds and runs the in-tree native CTests on Linux
Release, Linux ASan/UBSan, macOS ARM64 and Windows x64. Linux/macOS use the
runner's Clang; Windows and all its dependency packages use LLVM-MinGW UCRT.
The Windows job currently compares exports with `abi/quantapdf-v2.exports`
using `llvm-readobj --coff-exports`. Under the [current plan](native-feature-plan.md),
that historical filename is not an API/ABI compatibility promise. Update the
intended export manifest with the current header when an API changes.

`ci-native` and `ci-asan-ubsan` are separate from developer presets. The shared
vcpkg toolchain chainloads the selected compiler, and both C and C++ project
compilation use ccache. No Clang version checks or compiler smoke projects run.

Cache layers follow SaltsCore's design:

- vcpkg binary packages and source downloads are cached by OS, architecture,
  exact triplet, shared overlay revision, runner image, Windows compiler release
  and product manifest. vcpkg still validates package ABIs on restoration.
- ccache uses compiler-content identity, a 512 MiB limit and independent entries
  per platform/preset. Each source revision saves a new entry and restores the
  most recent compatible entry. Cache statistics are reported after building.
- Dependencies are saved after configure; compiler results are saved after a
  successful build, even if a later runtime test fails. CMake build trees are
  never restored as caches.

The shared infrastructure is fixed at the curl-only revision that removed
Mono/NuGet and replaced compiler downloads with curl. Native ccache archives
also use curl and pinned SHA-256 values. Product cache misses build pinned
sources into the local vcpkg files cache; they do not require every dependency
ABI to have been published to GitHub Packages. No installer/consumer projects
are built by CI. Runtime CTests, sanitizers and the real Windows export check
remain the acceptance gates.

## Slate builds

The [Slate project](../slate.json) uses the same native code and
[vcpkg manifest](../vcpkg.json) as CI. The [host toolchains](../slates/toolchains.json)
select LLVM-MinGW on Windows and Clang on Linux and macOS.
Run `slate exec restore` from the repository root with the pinned vcpkg
executable on `PATH`. It installs the host triplet into `vcpkg_installed`
and verifies qpdf 12.4.0 and the dependency notices.

On Windows, `LLVM_MINGW_ROOT` points to the LLVM-MinGW installation.
The vcpkg process also needs `VCPKG_OVERLAY_TRIPLETS` pointing to the
shared triplets directory and the two toolchain settings exported by the
Windows setup. Set `LLVM_MINGW_DEPENDENCY_TOOLCHAIN_FILE` to
`qigao-toolchain.cmake` and `LLVM_MINGW_HOST_DEPENDENCY_TOOLCHAIN_FILE`
to `qigao-host-toolchain.cmake` using absolute paths under that installation.

Use `slate test --preset release-tests --list` to compare the enabled
test names with `ctest --preset ci-native -N` on the same host. Update
[the native test manifest](../tests/native/module.json) with the corresponding
CTest entries when the suite changes. The installed CJK font test runs on
Windows. Each filtered corpus case prepares and verifies its own inputs in a
temporary directory so it can run independently. The Linux sanitizer preset
is `asan-ubsan`. Release libraries, test builds and sanitizer builds have
separate output directories.

## Failure behavior and development direction

Fail fast or let it fail. Native command failures terminate their script;
PowerShell scripts must propagate native exit failures as well as cmdlet
exceptions. No catch-and-continue, alternate toolchain/backend, environment
probe or compatibility path is part of CI. The caches accelerate the same
pinned build rather than select a different implementation after an error.

Debug/O1 ASan/UBSan, the existing runtime tests and current export verification
remain real checks. Their test count and historical ABI contents are not frozen.
A1 cleans up old script/API guard layers; A7 brings relevant SDK behavior tests
and actual release artifacts into this same in-tree workflow. See
[the feature plan](native-feature-plan.md) and
[product verification](product-conformance.md).

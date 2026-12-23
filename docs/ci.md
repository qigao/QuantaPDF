# Native LLVM CI

[Native CI](../.github/workflows/ci.yml) uses Slate 0.1.27 for each job.

| Host | Preset | Compiler |
| --- | --- | --- |
| Linux x64 | `release-tests`, `asan-ubsan` | Clang |
| macOS ARM64 | `release-tests` | Clang |
| Windows x64 | `release-tests` | LLVM-MinGW UCRT |

The Linux sanitizer preset uses Debug with `-O1`, full debug information,
frame pointers, ASan and nonrecovering UBSan. Each preset has its own build
directory. All jobs build and test the full enabled graph.

## Slate builds

Use [the project](../slate.json) and [host toolchains](../slates/toolchains.json)
with Slate, Ninja, ccache, Python 3 and the pinned vcpkg executable on `PATH`.
The workflow pins the Slate setup action, LLVM setup and vcpkg cache revision.
On Linux and macOS, add the directories containing Clang and `llvm-ar` to `PATH`.

On Windows, set `LLVM_MINGW_ROOT` to the LLVM-MinGW installation and put
its `bin` on `PATH`. For vcpkg, use the shared `VCPKG_OVERLAY_TRIPLETS`
directory and the `LLVM_MINGW_DEPENDENCY_TOOLCHAIN_FILE` and
`LLVM_MINGW_HOST_DEPENDENCY_TOOLCHAIN_FILE` values exported by the Windows
setup. These settings apply to dependency builds.

```sh
slate exec restore
slate build --preset release-tests
slate test --preset release-tests
```

`restore` installs the [manifest](../vcpkg.json) for the host triplet into
`vcpkg_installed` and checks qpdf 12.4.0 and the dependency notices. For
the Linux sanitizer job, use `--preset asan-ubsan` for both build and test.

Register cases in [the native test manifest](../tests/native/module.json).
Use `slate test --preset release-tests --list` to see the enabled cases.
The installed CJK font test runs on Windows. Each filtered corpus case
prepares and verifies its own inputs in a temporary directory.

## SDK checks

Each `release-tests` job also stages a separate release SDK without private
test hooks. The SDK check inspects the installed files for test-only source
data and verifies the project license and third-party attribution.

```sh
slate build --preset release
slate install --preset release --target quantapdf --components runtime,dev --prefix build/sdk
slate exec check-sdk -- build/sdk
```

Windows compares both DLLs with [the export manifest](../abi/quantapdf-v2.exports)
using `llvm-readobj --coff-exports`. Update the manifest together with the
public header when the intended exports change.

```sh
slate exec check-exports -- build/slate-tests/bin/quantapdf.dll
slate exec check-exports -- build/sdk/bin/quantapdf.dll
```

## Caches and failures

- vcpkg package and source caches use the OS, architecture, triplet, shared
  overlay revision, runner image, Windows compiler release and product
  manifests. vcpkg validates package ABIs and builds missing packages from
  pinned sources. CI saves these caches after dependency restoration.
- ccache uses compiler-content identity, a 512 MiB limit and separate keys
  per platform and preset. CI reports cache statistics and saves compiler
  results after a successful build, even if a later test fails. Build trees
  stay local to each job.
- External downloads use curl. The ccache setup checks pinned SHA-256 values.
  A failed native command stops the current script. CI excludes toolchain
  probes, standalone installer/consumer projects and alternate backends.

See the [feature plan](native-feature-plan.md) and
[product verification](product-conformance.md) for the remaining SDK work.

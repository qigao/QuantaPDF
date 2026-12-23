# Product verification

The [current feature plan](native-feature-plan.md) replaces the former staged
product gate. Verification follows actual PDF functions and the current API.
There is no compatibility requirement for old declarations or old test layouts.

## What runs today

[Native CI](../.github/workflows/ci.yml) runs the [Slate test suite](../tests/native/module.json)
on Linux x64, macOS ARM64 and Windows x64. Use the [native setup](ci.md#slate-builds)
and run the full suite from the repository root.

```sh
slate exec restore
slate build --preset release-tests
slate test --preset release-tests
```

Linux CI also builds and tests with `--preset asan-ubsan`. The release jobs
stage the SDK and check its license notices and test-data exclusions. Windows
checks the actual DLL exports in both the test build and the installed SDK.

The native suite tests rendering against expected pixels and checks failure
results and ownership. The backend foundation case exercises the built-in
document operations, reopens a rewritten PDF, and reads a rendered bitmap
after the page and document have been released. External PDF fixtures retain
their original provenance and go through the same native renderer.

[Native CI #2407](https://github.com/qigao/QuantaPDF/actions/runs/41626185987)
recorded 69 tests at `c68b89346aa2e3f01cd4c17daeee6aea7cdbd3b0`. That count
belongs to the historical revision. Use `slate test --preset release-tests --list`
to see the cases enabled on the current host. CI excludes standalone
installer/consumer projects and release artifact uploads.

## Functional coverage to finish

| Function | Existing evidence | Work needed |
| --- | --- | --- |
| Native painting/geometry | Source originals, pixel references, Clip/Stroke and device tests | General ordered pages and full geometry (A2) |
| Text/fonts/images | Selected TrueType/CID and RAW/Flate tests | General combinations and wider formats (A3/A4) |
| Form/alpha/pattern/appearance | Some writer/Composer code and historical tests | Actual native output (A5) |
| Document/edit/export/compose/security APIs | Implementations and legacy tests exist; one annotation transaction test is in the native suite | Port relevant tests to current APIs and run the functions promised by the release (A6) |
| Ownership/failure | Real Context/Source/C11 failure and lifetime tests | Keep useful correctness coverage without compatibility/defensive guard targets (A1/A7) |
| SDK artifacts | Release SDK staging, test data and license checks, Windows export verification | Build identities, checksums and published platform artifacts (A7) |

Test counts can change. Rewrite old callers when the API changes. A private
primitive passing, an intentionally unsupported case, or code merely existing
is not evidence that a public feature works.

## Verification rules

- Test full observable behavior: original input, requested operation, resulting
  pixels/objects/bytes and a usable output. Use independently authored expected
  values or mathematical references for pixel/geometry claims.
- Stop at a real failure and retain its cause. Do not skip an operation, select
  another backend or turn an unimplemented feature into a passing empty result.
- Test normal multi-paint pages, text/font combinations, scanned images,
  composite graphics and reopened edited/generated documents as they are added.
- Move valuable existing SDK tests into the existing in-tree organization; do
  not create installer/consumer projects, compatibility suites or probe builds.
- Retain exact commit/run identities for reported results. Historical failed
  runs remain historical failures; a candidate run is not a merged-head run.
- Update the current export manifest with the header. It verifies intended
  exports, not an obligation to preserve an old ABI.

Old measured fixtures and reports remain useful history, not a requirement to
retain a bug, a profile-specific refusal, a fixed number of tests or a tiny
experimental resource ceiling. Beta coverage is the declared implemented
feature set and its actual artifacts, not completion of unrelated frameworks.

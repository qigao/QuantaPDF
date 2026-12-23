# QuantaPDF

QuantaPDF is a native PDF library with a C11 interface, qpdf for PDF file
structure/read/write, and a native C11 renderer.

## Current direction

**Fail fast or let it fail. No defensive programming. No API/ABI compatibility
obligation.** Errors end the current operation or script and retain their cause.
APIs, records, enum values, ownership rules and package targets may be changed
or removed directly. Update the implementation and its callers together.

The current design and missing-feature inventory is
[the native feature plan](docs/native-feature-plan.md). Repository development
rules are in [AGENTS.md](AGENTS.md). Older issue stages and architecture specs
are historical; they do not require compatibility layers or new frameworks.

## What exists, and what remains

| Area | Current state | Next work |
| --- | --- | --- |
| PDF structure and document operations | qpdf-backed open/read/edit/export/merge and observation APIs exist | Exercise the current API through the full relevant SDK regression set |
| [Page content editing](docs/native-sdk.md#page-content-editing) | [Pick](docs/native-sdk.md#selecting-an-object-at-a-point), move, delete or replace objects, including [objects inside shared Forms](docs/native-sdk.md#editing-inside-a-form). [Detect paragraph candidates and reflow text across pages](docs/native-sdk.md#paragraph-detection-and-cross-page-reflow) | Automatic pagination, general reading order and editing tagged structure |
| [Redacted copy](docs/native-sdk.md#exporting-a-redacted-native-pdf) | Retain searchable text, cut paths and vector masks, clear image samples and flatten supported widget appearances. [Image-only export](docs/native-sdk.md#exporting-a-redacted-image-copy) is a separate choice | XFA, unsupported appearances, sampled or calculator mask functions and fonts that disallow editable subsetting |
| Native rendering | Ordered Path/Image/Text/Clip scenes, [solid and dashed lines and curves](docs/native-sdk.md#path-strokes), [RGB and transparent RGBA regions](docs/native-sdk.md#page-regions-and-transparency) and quarter turns | Additional color spaces, degenerate joins, arbitrary display angles and larger pages |
| Fonts and text | [WinAnsi](docs/native-sdk.md#winansi-truetype), [glyph names and Differences](docs/native-sdk.md#glyph-names-and-differences), [symbolic TrueType](docs/native-sdk.md#symbolic-truetype) and CID FontFile2, [embedded CMaps, 31 horizontal CJK encodings and UseCMap inheritance](docs/native-sdk.md#horizontal-cmaps), [Windows CJK font substitution](docs/native-sdk.md#installed-cjk-fonts-on-windows), subsetting, outlines, [transformed text](docs/native-sdk.md#transformed-text), [fills, strokes, text knockout, invisible text and glyph clipping](docs/native-sdk.md#text-rendering-modes) | Vertical writing, other font formats, installed fonts outside Windows and extraction geometry |
| Images and color | [Gray, RGB and CMYK paints](docs/native-sdk.md#device-colors), [inline images and stencils](docs/native-sdk.md#inline-images-and-stencils), RAW/Flate and JPEG images, affine placement and image masks | ICC color management, additional color spaces and scanned-image codecs |
| Composite graphics | [Ordinary Form XObjects](docs/native-sdk.md#form-xobjects), path opacity, blend modes and vector soft masks | Transparency groups, shading, patterns and annotation appearances |
| Delivery | Native platform CI is green on the recorded baseline | Current feature/API documentation, ordinary-file coverage and release packages |

The current Source frontend still has small fixed profile restrictions.
Those are implementation limitations to remove, not the desired product scope.
Writing a PDF construct does not imply that native page rendering implements it.
The native renderer reports unsupported content directly.

The plan records exact merged/candidate identities. In particular, an unmerged
PR is not part of the current library even when its own CI passes.

## Build and test

Use the pinned dependency/compiler environment from
[the workflow](.github/workflows/ci.yml) and [CI notes](docs/ci.md).
Windows uses LLVM-MinGW; Linux/macOS use runner Clang. Both compiler and
package/download caches reuse the same build inputs. External downloads use curl.

### Slate

Use Slate 0.1.27, Ninja, ccache, Python 3 and the pinned vcpkg executable
on `PATH`. On Windows set `LLVM_MINGW_ROOT` in your environment or in
`.env` as shown in [.env.example](.env.example). Keep the triplet overlay
and dependency toolchains from [the native setup](docs/ci.md#slate-builds).

```sh
slate exec restore
slate build --preset release-tests
slate test --preset release-tests
slate install --preset release --target quantapdf --components runtime,dev --prefix build/sdk
```

`release-tests` is the default. For a focused run, use
`slate test --filter native_content_edit`. The `release` preset builds the
SDK without private test hooks. Slate consumers can import
`build/sdk/share/slate/quantapdf/pkg.json` through `libraries` and depend on
`quantapdf`.

### CMake and CTest in CI

```sh
cmake --preset ci-native
cmake --build --preset ci-native
ctest --preset ci-native --stop-on-failure
cmake --install build/ci-native --prefix stage/sdk
```

The sanitizer preset `ci-asan-ubsan` uses Debug with `-O1`, debug symbols,
ASan/UBSan, nonrecovering UB and frame pointers. Native command failure ends
execution; there are no compiler-version probes or installer/consumer test projects.

At the 2026-11-03 baseline, top-level CMake registers `tests/native`.
Its 69 tests are evidence for that commit, not proof that every old SDK test
or every PDF feature has run. See [product verification](docs/product-conformance.md).

## SDK

The current header is [`quantapdf/quantapdf.h`](include/quantapdf/quantapdf.h).
The current CMake entry is:

```cmake
find_package(QuantaPDF CONFIG REQUIRED)
target_link_libraries(my_application PRIVATE QuantaPDF::QuantaPDF)
```

Use the header and library from the same build. Version numbers identify builds;
they do not select a compatible older API. Existing versioned factories and
record-size negotiation are cleanup work in A1, not a promise to keep them.

The [current SDK notes](docs/native-sdk.md) cover the interface and package.
The [runtime cutover record](docs/native-runtime-cutover.md) preserves measured
implementation history. The former detailed API examples remain available in
[the baseline README](https://github.com/qigao/QuantaPDF/blob/c68b89346aa2e3f01cd4c17daeee6aea7cdbd3b0/README.md)
as a source snapshot, not a compatibility contract.

## Beta scope

A developer Beta should provide a useful current API, ordinary multi-paint
pages, common embedded text/images, basic document output and creation,
corresponding real-file tests and usable packages. The feature plan lists the
remaining work and the explicitly deferred features. Completing every advanced
PDF or host-integration feature is not a prerequisite for that Beta.

## License

See [LICENSE](LICENSE) and [THIRD_PARTY.md](THIRD_PARTY.md). qpdf, ZLIB and JPEG
remain private build dependencies.

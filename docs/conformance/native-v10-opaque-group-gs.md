# Public Native V10 page groups and graphics states

This is the **production Source V10 admission** needed for the pinned
`tests/external_source_corpus/documents/pdfium.black-original-v1.pdf`,
not a second PDF renderer, an assumption that arbitrary PDF transparency is
implemented, or a copy of the old Graph/Composer-to-C11 implementation.

The reviewed original is the unchanged Cairo 1.13.1-produced 923-byte
`black.pdf` (SHA-256
`41974886a825bb43056bc121a96780577b4f537c7776e705e485c55a1230bf4d`).
Its page is 612×792, paints a solid black PATH using normal `/a0 gs`,
and declares an isolated DeviceRGB transparency `/Group`.
The only native output is the existing single C11 renderer's opaque PATH
pixels; test-only QPDF may inspect or author original fixture bytes, never
provide output pixels or fallback.

## Exact opt-in /Group

The Page `/Group` dictionary accepts only `/Type`, `/S`, `/I`, `/K` and
`/CS`. It requires `/S /Transparency`. The optional values are
`/Type /Group`, `/K false`, `/CS /DeviceRGB` and a boolean `/I`.
A top-level page rendered directly on the output medium is isolated
regardless of `/I`. An omitted color space uses the native RGB device.
This rule does not extend to nested Form groups. See
[PDF Reference 1.7, page 558](https://opensource.adobe.com/dc-acrobat-sdk-docs/pdfstandards/pdfreference1.7old.pdf#page=558).
Wrong types return FORMAT and unsupported semantics return UNSUPPORTED
without publishing partial output.

## Exact opt-in gs

The original `gs` operator takes exactly one name resolved from the
effective bounded inherited Page `/Resources /ExtGState`. The external
sample uses opaque Normal paint. The current regression set also checks
independent fill and stroke alpha and Multiply. Unknown entries, overprint,
invalid alpha and the incomplete soft mask in the negative fixtures fail
before publishing pixels.

Tests require the exact unchanged external PDF to render 612×792
**all black RGB8** at 72 DPI, repeat identity/retained owner lifetime,
and strictly rejected synthetic negative group/state variants. The
existing external SHA/license admission still verifies all seven files;
the real opaque-black positive has its own public V10 pixel evidence.
Older V1–V9 Source signatures and the private C11 renderer remain unchanged.

## Work budget: no raised limits

The existing pure C11 V1 PATH sampler conservatively charged all four
edges at each of the 16 antialias samples. The original 612×792 full-page
black rectangle therefore required 31,021,056 edge checks and refused the
public 8,000,000 maximum even after correct Source admission.

The **same** C11 raster now recognizes a full-device rectangle only from
its actual flattened, exactly connected, four distinct axis-aligned
corner edges with no Clip and normal opaque fill. The geometry proves
that all 16 samples of every device pixel lie inside under both
nonzero and even-odd winding. It uses the existing RGBA blending code
with 16/16 coverage, charging the unchanged limit a conservative **one
coverage decision per original sample**: 612×792×16 = 7,755,264.

Any partial rectangle, diagonal/self-crossing path, Clip, generic curve
or Stroke retains full generic edge work accounting. A one-less
max_sample_tests still fails atomically; even a larger true full-page
rectangle still refuses if 16×pixels exceeds 8,000,000. A standalone
pure-C11 CTest verifies the exact black pixels, winding parity, repeated
pixels and every negative limit/geometry case. There is no second raster
or provider retry.

## Integration

Do not modify `tests/external_source_corpus/manifest.json`:
its earlier `supported-path-clip` label is historical metadata, not an
automatic public Native V10 capability. The external-remaining negative
receipt must instead omit this newly admitted original and retain strict
rejection/recovery for the other **three** unqualified originals.
The one original external black pixel-positive is counted once in this
specific CTest, not by a manifest-only `native_conformance_passed_count`.

Keep resource budgets and installed ABI unchanged. Review the parent
Draft dependency stack and exact HEAD CI before any production cutover.

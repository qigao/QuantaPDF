# Native image observations

The public image snapshot API now uses the structure provider and bounded
native decoding. It does not open PDFium. Image occurrence placement is read
from original page/Form contents; samples and quads are copied into the
existing detached snapshot layout. Page/document owners may be destroyed
before image inspection or bitmap creation. No new public ABI is introduced.

## Admitted image observations

- Repeated Image XObjects, inline images, inherited page resources, local Form resources,
  nested Form matrices and q/Q placement across multiple content streams.
- Visible page-box intersection, inherited quarter rotation and leaf UserUnit
  produce public display-coordinate quads. Unlike the former image adapter,
  UserUnit is applied explicitly, consistently with page bounds and links.
- DeviceGray/DeviceRGB/DeviceCMYK samples at 1/2/4/8/16 bits, row padding, Decode
  ranges, named resources and Indexed palettes with device bases.
- Bounded qpdf lossless stream decoding, including predictor processing.
  The C decoder uses libjpeg and checks the original dimensions, component
  counts and working budget before
  pixel allocation. The JPEG tests cover baseline and progressive scans,
  lossless wrappers and explicit DCT ColorTransform 0/1.
- Intrinsic grayscale soft masks, explicit bitmap masks, independent mask
  dimensions, Matte correction, color-key masks and nonstroking alpha from gs.
  The retained bitmap is RGB or premultiplied RGBA. Fully opaque masks preserve
  RGB output. q/Q restores placement and opacity independently of resources.
- A standalone stencil retains its one-bit source metadata. The snapshot
  applies Decode, nonstroking device color and opacity separately for every
  occurrence. A transparent sample has zero premultiplied RGB.

Rendering and extraction share the image decoder. Plain and structured
text use [native source interpretation](native-text.md).

## Refusal and work bounds

Unknown operators, ICC and calibrated spaces, pattern-colored stencils,
external graphics-state soft masks and custom transfer functions are not
admitted. Unsupported cases return an explicit error with no partial image list.

Each projection bounds decoded content to 8 MiB, retained pixels to 64 MiB,
occurrences to 4,096, operator/lookup visits to 1,000,000, Form depth to 32,
graphics saves to 128 and filter chains to 16. Each new image also needs room
for its worst-case RGBA size before decoding. Source dimensions, row sizes,
sample counts and JPEG dimensions are checked independently. These output
limits are not an aggregate quota for every allocator internal to qpdf or
libjpeg. Parser streams live in a temporary QPDF instance. Repeated observation
does not add synthetic streams to the source provider's document.

## Verification

`quantapdf.native_inline_images` checks page and Form placement, inline
abbreviations, binary rows, chained filters, per-occurrence stencil colors,
detached lifetimes and late errors. `quantapdf.native_inline_images_oom`
checks repeated Form budgets and failed image publication.

`quantapdf.native_image_depth` and `quantapdf.native_jpeg_images` compare
rendered and extracted samples with expected pixels. The cases include
Indexed/Decode, masks, wrapped JPEG, ColorTransform and malformed resources.
`quantapdf.native_form_xobjects` checks scope, placement and detached snapshots.

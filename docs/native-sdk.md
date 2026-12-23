# Current native SDK

The [feature plan](native-feature-plan.md) and [repository rules](../AGENTS.md)
supersede the old API stability policy. **No public/private API or ABI must
remain compatible.** Changes update the implementation, current header,
repository callers and tests together. Do not introduce old-name aliases,
versioned record adapters, deprecated factories or migration providers.

## Current build boundary

`include/quantapdf/quantapdf.h` declares the current C11 interface. qpdf objects,
C++ implementation types and native raster implementation records remain
internal because callers do not need them for the PDF operations.

C calls use the current declarations, native record layout and matching
platform libraries. `size_t` maps to the caller's native size type; C `int`,
`uint32_t`, `float` and `double` keep their declared representation. Text and
paths use UTF-8. These are current calling requirements, not cross-version
negotiation or guarantees about future layouts.

`quantapdf_render_options`, `quantapdf_composer_graphics_state_options` and
`quantapdf_composer_soft_mask_options`, plus Composer Path/Clip options and dash
patterns and `quantapdf_composer_image_options`, are current complete records: initialize all fields; they have no
`struct_size` negotiation. Graphics states consume their Clip/SMask IDs directly;
Paths consume their graphics-state, fill/stroke paint IDs and transform directly.
Image draws consume their fit and graphics-state ID directly, with no V1/V2 GS
reader or field-copy adapter. Current callers initialize both Image fields.
Zero omits an optional resource reference. Composer normalizes an all-zero Path
transform to identity once when accepting the operation. Source, SVG, the writer
and C11 raster use the complete Path record without a V1–V4 field boundary.
Other areas of the header still contain
ABI-version macros, size fields, V1/MIN_SIZE constants and duplicate factories;
their cleanup remains A1 work, without compatibility obligations.

## One ownership and error model

Objects have their declared owner and one destruction path. Context references,
Document/Page relationships and owned results are ordinary lifetime rules.
Borrowed views are used while their owner lives. Returned owned bytes/handles
are released through their current release operation.

A loaded Page retains its Document. `quantapdf_close` releases the caller's
Document reference; loaded Pages still render after that call and after the
caller drops its Context reference. The final Page releases qpdf, source bytes
and password; a completed Bitmap independently retains its Context and pixels.
The native renderer borrows the already opened/decrypted qpdf document for
Source construction and publishes owned IR, including decoded image/font data,
before the C11 raster runs. It does not reopen or reserialize original bytes.
Password-bearing Documents use the same renderer. qpdf directly parses the
selected Page's original content streams, including filter arrays/chains and
mixed encodings across a Contents array. Source parses these streams without
copying the decoded page into a second document. Tested content filters include
RAW, Flate, ASCIIHex, ASCII85 and RunLength. The only Source entry,
`quantapdf_qpdf_page_to_ir`, takes the opened
Document, selected page index and current page-work limits. The old byte-based
versioned entries, fixture selector and capability-policy matrix are removed;
current Source code lives in `qpdf_page_ir.h/.cpp`. Page-work limits have no
whole-file byte cap. Public rendering has no four-stream/64-KiB Contents admission cap.
Explicit internal content budgets count selected streams before parsing and
qpdf's actual decoded content bytes before interpretation; they do not bound
qpdf's transient decode buffer allocation. Two Image paints may retain a frozen
Clip for the first and GS0 after an actual Q restore for the second; the same
C11 ordered compositor consumes both. Tests include clear/encrypted files larger
than 3 MiB and independent full-RGB restored-image references. Fixed paint,
geometry, font and DPI limits remain A2 work. Fill/Image q/Q state uses one
dynamic frame stack for CTM, colors, saved Clip identity and currently interpreted
stroke metadata. That interpreter no longer applies a 16-frame or 512-token gate;
actual content/paint budgets still apply. The current path belongs to the content
stream and survives q/Q; its segments retain their own construction CTM. Tests cover 4097 nested frames, long
balanced state traffic, selected/encrypted/split-stream pages and real full RGB.
Text-internal state and the general ordered scene remain A2/A3 work. Failed open/render calls
publish no handle/Bitmap and preserve the failure status. Do not add a wrapper to preserve an old ownership rule. The current
implementation has not acquired a concurrency guarantee from this design;
independent/same-object concurrency must be implemented and tested if exposed.

Fill, Stroke, decoded Image and original Text outlines share one ordered
C11 geometry owner and final surface for the currently published Clip graphs.
Each draw retains its actual Clip leaf set, including Q-restored GS0 and sibling
roots. Coverage composites directly as n/16; adding an empty Text show does not
change Fill/Image bytes. Single-root Fill/Image publication uses the same
ordered builder as Text scenes. Reverse Image/Fill/Text siblings produce public
Bitmaps through this common path. Their old three-paint V5 compilers and
prepared classifiers have been removed. Font coverage, complex paint servers,
curve stroking and page geometry still have limits.

An actual parse, decode, I/O, allocation, write or unimplemented-operation
failure ends that operation. Keep the cause and translate it once at a C entry.
Do not unwind a C++ exception through a C caller. Do not catch an error to
continue, retry another provider, repair the input or return partial success.
Temporary resources are destroyed by their owner on exit.

Internal routines use their documented inputs and invariants. PDF grammar and
resource decoding belong to their responsible parser, rather than repeated
argument/state/resource guard chains throughout the runtime. No defensive
compatibility or recovery framework is required.

## Page content editing

Use `quantapdf_pdf_edit_begin` to create a private working document. The
original file and previously returned snapshots keep their contents. All page
and object indices start at zero. These calls return `QUANTAPDF_OK` on success.

| Function on an open edit | Arguments and result |
| --- | --- |
| `quantapdf_pdf_edit_page_objects` | Pass the page index, a caller-owned array of kinds, its capacity and a required count pointer. Pass `NULL, 0` to count. Success writes up to capacity entries and the full count. On failure the count is zero and the array is untouched. |
| `quantapdf_pdf_edit_hit_test` | Pass the page index, displayed point, rendering DPI and a required index pointer. Returns the topmost occurrence painting the selected pixel. A miss succeeds with `SIZE_MAX`. |
| `quantapdf_pdf_edit_object_move` | Pass the page index, object index and a displacement in displayed points. Positive x moves right and positive y moves down. |
| `quantapdf_pdf_edit_object_delete` | Remove the occurrence at the supplied page and object indices. Subsequent indices shift down by one. Enumerate again before choosing another object. |
| `quantapdf_pdf_edit_object_replace` | Pass the page index, object index, displayed top-left origin and a borrowed single-page Composer. The inserted Form occupies that index in paint order. The caller can release the Composer immediately after the call. |
| `quantapdf_pdf_edit_reflow_text` | [Replace multiple text blocks](#reflowing-text-across-frames) on one page with a UTF-8 paragraph using one registered TrueType font. |
| `quantapdf_pdf_edit_export_redacted` | [Export a native PDF](#exporting-a-redacted-native-pdf) with selected regions removed. Keep searchable text and vectors where supported. |
| `quantapdf_pdf_edit_export_redacted_raster` | [Export an image-only PDF](#exporting-a-redacted-image-copy) at an explicit DPI. |

The list follows top-level content stream order. A text block runs from
`BT` through `ET` and contains at least one show operator. A painted path
can contain several subpaths. Inline images count individually. Each `Do`
invocation counts once, even if it reuses an Image or Form. Top-level calls
treat each Form as a unit. A removed text block leaves state changes needed by
later blocks in place. Shared resources and metadata can still contain the
original data. **Never use deletion or replacement for secure redaction.**

Coordinates use the effective page crop, rotation and UserUnit. The Composer
page dimensions set the replacement size in points. Its background is omitted.
Its fonts and images are local to the Form. Existing page clipping and graphics
state such as opacity can affect the result. Choose a font covering the new
characters with `quantapdf_composer_add_font` and use
`quantapdf_composer_draw_embedded_text` with `wrap = 1` for line wrapping
within the supplied bounds. Other objects and pages keep their positions.
Use `quantapdf_composer_draw_image` for a replacement image.

For example, this C function accepts a prepared replacement and returns a
snapshot owned by the caller. Save it with `quantapdf_output_save_file` and
release it with `quantapdf_drop_output`.

```c
quantapdf_status replace_first_title(quantapdf_document *doc,
    const quantapdf_composer *title, quantapdf_output **out)
{
    quantapdf_pdf_edit *edit = NULL;
    quantapdf_page_object_kind first;
    size_t count = 0;
    if (!out) return QUANTAPDF_ERROR_ARGUMENT;
    *out = NULL;
    quantapdf_status status = quantapdf_pdf_edit_begin(doc, &edit);
    if (status != QUANTAPDF_OK) return status;
    status = quantapdf_pdf_edit_page_objects(edit, 0, &first, 1, &count);
    if (status == QUANTAPDF_OK && (!count || first != QUANTAPDF_PAGE_OBJECT_TEXT))
        status = QUANTAPDF_ERROR_ARGUMENT;
    if (status == QUANTAPDF_OK)
        status = quantapdf_pdf_edit_object_replace(edit, 0, 0,
            (quantapdf_point){36, 48}, title);
    if (status == QUANTAPDF_OK)
        status = quantapdf_pdf_edit_snapshot(edit, out);
    quantapdf_drop_pdf_edit(edit);
    return status;
}
```

An invalid index, nonfinite point or empty or multipage replacement returns
`QUANTAPDF_ERROR_ARGUMENT`. Links and outlines in a replacement, targeting
marked or clipping paints, editing paths with intervening state changes and
placing content through singular transforms return `QUANTAPDF_ERROR_UNSUPPORTED`.
Pages with shading paints are outside this editor's scope. The current editor
accepts up to 1,024 content streams, 8 MiB of decoded page contents including
separators, one million qpdf content callbacks and 64 operands per operator.
These are editing limits. Parsing, memory and writer errors propagate to the
caller. A failed edit publishes no page change.

### Selecting an object at a point

Use the DPI of the rendered page and a point measured from the top-left of
the displayed crop in points. Intrinsic page rotation and UserUnit are already
included. Undo any additional viewer rotation and add back the rendered
region's pixel offset before converting a click. For an unrotated full-page
bitmap, the following C function moves the object under a zero-based pixel
center. A click on empty space leaves the page unchanged.

```c
quantapdf_status move_at_pixel(quantapdf_pdf_edit *edit, int page,
    int x, int y, float dpi, quantapdf_point delta)
{
    if (!(dpi > 0)) return QUANTAPDF_ERROR_ARGUMENT;
    quantapdf_point point = {(x + 0.5) * 72.0 / dpi, (y + 0.5) * 72.0 / dpi};
    size_t index;
    quantapdf_status status = quantapdf_pdf_edit_hit_test(edit, page, point, dpi, &index);
    if (status != QUANTAPDF_OK || index == SIZE_MAX) return status;
    return quantapdf_pdf_edit_object_move(edit, page, index, delta);
}
```

The test uses the native 4×4 sample grid and selects the last paint with
nonzero 8-bit alpha at that pixel. Clipping, glyph outlines and image masks
apply. Even a paint matching the backdrop color can be selected. The implicit
page background has no index. An explicit background rectangle does. A Form
hit identifies its outer invocation, including Forms inserted by replacement.
An invisible glyph or transparent image pixel leaves the paint below selectable.
Changing DPI can change which fine strokes touch a pixel.

The call borrows the current edit and returns a scalar index. Pick again after
a change. A hit identifies a paint occurrence and its ordinary editing
restrictions still apply. Blank or out-of-page points on supported pages return
`QUANTAPDF_OK` with `SIZE_MAX`. Invalid handles, page indices, nonfinite
coordinates, nonpositive or nonfinite DPI and null output pointers return
`QUANTAPDF_ERROR_ARGUMENT`. Errors leave a supplied index at `SIZE_MAX`.
Each call interprets the current page and samples one pixel. Both the edit
parser and native region renderer must support the page. In particular,
pages with annotations and the special full-page-only render paths remain
unsupported. Parsing, allocation and rendering failures propagate to the caller.

### Editing inside a Form

Use `quantapdf_page_object_path` when the application needs to select an
individual object inside a Form XObject. The caller owns the path. Its
`depth` counts valid entries in `indices`. For example, `{3, {1, 0, 2}}`
selects page occurrence 1, its child Form 0 and that Form's child 2. Indices
are local to each level. The path stores no document reference or permanent
identity. Use it with the same page and edit, and select again after changes.

| Function | Behavior |
| --- | --- |
| `quantapdf_pdf_edit_hit_test_path` | Accepts the same page, point and DPI as `hit_test`. It follows ordinary Forms down to the painted leaf. A miss succeeds with depth zero. Errors clear the supplied result. |
| `quantapdf_pdf_edit_path_objects` | Pass a parent path and the same array, capacity and count arguments as `page_objects`. A zero-depth path lists the page. A Form path lists its direct children. |
| `quantapdf_pdf_edit_path_move` | Pass a nonempty path and a displayed displacement in points. |
| `quantapdf_pdf_edit_path_delete` | Remove the occurrence at the supplied nonempty path. Later children of that parent shift down by one. |
| `quantapdf_pdf_edit_path_replace` | Replace the selected occurrence with a borrowed single-page Composer at a displayed origin. The inserted Form occupies its index. |

The following example selects the deepest painted object under a click and
moves it twelve points to the right. To move a surrounding Form instead,
shorten a successful path to the desired nonzero prefix before the move.

```c
quantapdf_status move_leaf(quantapdf_pdf_edit *edit, int page,
    quantapdf_point click, float dpi)
{
    quantapdf_page_object_path path;
    quantapdf_status status = quantapdf_pdf_edit_hit_test_path(
        edit, page, click, dpi, &path);
    if (status != QUANTAPDF_OK || path.depth == 0) return status;
    return quantapdf_pdf_edit_path_move(edit, page, &path,
        (quantapdf_point){12, 0});
}
```

Coordinates always use displayed page points. The editor composes the page
and enclosing Form transforms. Each Form keeps its original clipping box, so
moving a child outside that box may hide it. The editor copies only the
selected chain of invocations before publishing the page. Other invocations
of the same Forms retain their contents. Previous snapshots remain independent.

The path holds a page occurrence and up to 32 further indices. A missing
index, invalid depth or non-Form ancestor returns `QUANTAPDF_ERROR_ARGUMENT`.
An ancestor cycle returns `QUANTAPDF_ERROR_FORMAT`. Replacement needs room
for another Form. Entering transparency groups, optional content, external
references, OPI or structurally tagged Forms for editing is unsupported.
These cases and exceeding the 8 MiB decoded content budget along a selected
chain return `QUANTAPDF_ERROR_UNSUPPORTED`. The restrictions on editing
marked or clipping paints and secure redaction apply at every level.

### Reflowing text across frames

Use `quantapdf_pdf_edit_reflow_text` with a page index and a nonempty array of
`quantapdf_pdf_text_frame` values. Each frame pairs a distinct current text
object path with a positive rectangle inside the displayed page. Supply the
frames in reading order. The editor fills them in that order and keeps the
original paint order, so extraction in stream order can differ if the orders
disagree. Ordinary nested Forms are supported with the limits above.

For example, on a 620 × 760 point page, this function fills two columns
using paths obtained from the edit. Register a TrueType font covering the
paragraph with `quantapdf_composer_add_font` first. The Composer needs no page.

```c
quantapdf_status set_columns(quantapdf_pdf_edit *edit, int page,
    quantapdf_page_object_path left, quantapdf_page_object_path right,
    const char *utf8, const quantapdf_composer *fonts,
    quantapdf_composer_font_id font_id)
{
    const quantapdf_pdf_text_frame frames[] = {
        {left,  {44, 623, 245, 698}},
        {right, {330, 623, 531, 698}}
    };
    quantapdf_composer_embedded_text_options style = {0};
    style.struct_size = sizeof(style);
    style.font_id = font_id;
    style.font_size = 25;
    style.argb = 0xff103747u;
    style.line_height_multiplier = 1.5f;
    style.alignment = QUANTAPDF_COMPOSER_TEXT_ALIGN_LEFT;
    style.wrap = 1;
    return quantapdf_pdf_edit_reflow_text(edit, page, frames, 2,
        utf8, fonts, &style);
}
```

The call borrows the frames, NUL-terminated UTF-8 input, Composer and style
until it returns. Use an opaque color, positive size and line height,
`wrap = 1` and `graphics_state_id = 0`. The first baseline is at
`y0 + font_size`. Subsequent baselines advance by
`font_size * line_height_multiplier` through `y1`. Width uses glyph advances.
Wrapping prefers spaces and otherwise breaks between Unicode scalars. LF
starts a new line, CR is ignored, tabs become spaces and trailing spaces
are trimmed. A frame too short for a baseline or too narrow for the next
glyph is skipped. The bounds govern layout. Ink can extend beyond them,
and enclosing clips, opacity and Form boxes still affect rendering.

On `QUANTAPDF_OK`, the working page contains searchable text. Unused frames
keep their paths as empty text blocks. They can be filled again by path,
though a click on empty space cannot select them. Use
`quantapdf_pdf_edit_snapshot` to export the result. Any failure leaves the
working page unchanged, so the caller can adjust the frames or style and retry.

| Status | Examples |
| --- | --- |
| `QUANTAPDF_ERROR_ARGUMENT` | Empty frame list, duplicate path, non-text target, invalid bounds, unknown font ID or invalid style |
| `QUANTAPDF_ERROR_FORMAT` | Invalid UTF-8, missing glyph or malformed content |
| `QUANTAPDF_ERROR_UNSUPPORTED` | Text overflow, ambiguous glyph-to-Unicode mapping, unsupported ancestor, graphics state or font outline, or edit budget exceeded |

The call accepts up to 1,024 frames and 111,111 UTF-8 bytes. The page and
selected Form invocations share an 8 MiB decoded content budget before and
after the change. The application chooses the paragraph, frame geometry and
one style. Bidirectional layout and complex script shaping are unsupported.
Reflow is unsuitable for secure redaction.

### Paragraph detection and cross-page reflow

`quantapdf_pdf_edit_detect_paragraphs(edit, page_index, &items, &count, &utf8)`
reads one working page without modifying it. It returns one candidate per
eligible text object in paint order. Each item contains a zero-based
`paragraph_index`, a reusable `frame` with a path and estimated bounds,
the displayed font size, the fill ARGB and a byte offset and length into
`utf8`. Each byte range is followed by a NUL. Use the supplied lengths.
The caller owns both detached arrays and frees each with `quantapdf_free`.
No candidates yields success with two null pointers and zero count. On
failure the outputs are also empty.

```c
quantapdf_status inspect_paragraphs(quantapdf_pdf_edit *edit, int page,
    void (*visit)(const quantapdf_pdf_paragraph_frame *, const char *, size_t))
{
    quantapdf_pdf_paragraph_frame *items = NULL;
    size_t count = 0;
    char *utf8 = NULL;
    if (!visit) return QUANTAPDF_ERROR_ARGUMENT;
    quantapdf_status status = quantapdf_pdf_edit_detect_paragraphs(
        edit, page, &items, &count, &utf8);
    if (status != QUANTAPDF_OK) return status;
    for (size_t i = 0; i < count; ++i)
        visit(&items[i], utf8 + items[i].text_offset, items[i].text_size);
    quantapdf_free(utf8);
    quantapdf_free(items);
    return QUANTAPDF_OK;
}
```

The visitor in this example must copy any text or frames needed after the
function returns. Pass the reviewed frame values to the reflow call.

The detector follows ordinary Forms and groups consecutive horizontal
text objects by font, size, color, baseline spacing and indentation.
One text object always stays together, even if it spans several lines.
Mixed-style, tilted, invisible, off-page and empty objects can be skipped.
Marked content and unsupported extraction or editing operators can reject
the page. This is a geometric estimate. It does not perform OCR, recover
semantic reading order, infer connections across pages or measure unused
column width. Check the paths, bounds and line spacing before applying an edit.

`quantapdf_pdf_edit_reflow_pages` accepts distinct existing pages in the
order supplied by the caller. Each entry borrows a nonempty frame array.
The UTF-8 text, font and options follow the single-page rules above. The
1,024-frame limit and input and decoded-content budgets apply across the
entire call. No page is inserted or removed. Repeated pages, empty groups
and invalid targets return `QUANTAPDF_ERROR_ARGUMENT`. Overflow returns
`QUANTAPDF_ERROR_UNSUPPORTED` without changing any page. On success,
`quantapdf_pdf_edit_snapshot` retains searchable text and vector graphics.

```c
quantapdf_status rewrite_two_pages(quantapdf_pdf_edit *edit,
    const quantapdf_pdf_text_frame *first, size_t nfirst,
    const quantapdf_pdf_text_frame *second, size_t nsecond,
    const char *text, const quantapdf_composer *fonts,
    const quantapdf_composer_embedded_text_options *style)
{
    const quantapdf_pdf_flow_page pages[] = {
        {0, first, nfirst}, {1, second, nsecond}
    };
    return quantapdf_pdf_edit_reflow_pages(edit, pages, 2, text, fonts, style);
}
```

### Exporting a redacted native PDF

Call `quantapdf_pdf_edit_export_redacted` to create an independent copy of
the whole working document. The call borrows the edit and an array of 1 to
1,024 rectangles. Each rectangle uses a zero-based page index and displayed
page points measured right and down from the top left. No DPI is needed.

```c
quantapdf_status export_searchable_copy(quantapdf_pdf_edit *edit,
    quantapdf_output **out)
{
    const quantapdf_pdf_redaction regions[] = {
        {0, {36, 122, 316, 207}}, {1, {325, 620, 552, 703}}
    };
    return quantapdf_pdf_edit_export_redacted(edit, regions, 2, out);
}
```

On `QUANTAPDF_OK`, save the returned output separately with
`quantapdf_output_save_file` and release it with `quantapdf_drop_output`.
The edit, source, prior outputs and later ordinary snapshots remain unchanged.
The export rebuilds every page, including pages without rectangles. It
recreates resources from supported drawing operations. It omits the source
catalog, metadata, attachments, actions, tags, form structure, original font
programs, encryption and revision history. Protect the new file separately.

Both exports accept empty annotation arrays and discard links with no
normal appearance and an explicit zero-width border. When annotations are
present, the exporter snapshots the current edit and flattens supported
widget appearances on that private copy. The resulting paints are subject
to the same removal rules as page content. Interactive fields never survive.
XFA, `/NeedsRendering true`, widgets requiring new appearances and other
unsupported annotations fail the whole export, even on unselected pages.

| Page content | What the native export does |
| --- | --- |
| Filled TrueType text | Remove the whole glyph when its cell or conservative outline bounds intersect a region. Omit invisible mode 3 and zero-opacity text. Rebuild surviving outlines, positions and Unicode mappings. Each retained glyph needs one supported Unicode scalar. |
| Upright, axis-aligned gray or RGB images | Clear intersecting decoded samples per placement, rounding outward to whole texels. Clear matching alpha samples and discard hidden colors under zero alpha. Retained images require non-interpolated 8-bit samples and any supported alpha plane must have matching dimensions. |
| Solid vector paths | Subtract the union of regions from the visible geometry. Preserve disjoint paths. Clip lines and cubic fills with their winding rule. Expand intersecting supported positive-width strokes into filled outlines before cutting. |
| Vector clipping | Cut the paint and each retained clipping path independently. Preserve winding, holes and intersections of successive `W` and `W*` clips. |
| Transparency | Preserve supported constant fill and stroke alpha and blend modes. Merge overlapping knockout text within a common font and transform basis. Reduce a single rectangular soft-mask paint to coverage and opacity where possible. Rebuild supported multi-paint alpha and luminosity masks from cut vector geometry. |

Within vector soft masks the exporter preserves paint order, knockout,
opacity, projected luminosity and numeric exponential or stitching transfer
functions. It rejects sampled tables and calculator programs to avoid
copying source streams. A rebuilt clip graph may contain at most 1,024
node visits per root, counting repeated references. The exporter also
limits subdivision work and repeated emission of shared clip geometry.

The exporter checks each retained physical font, including installed CJK
substitutes on Windows. It accepts only `OS/2.fsType` values 0 and 8 and
preserves that value in the new subset. Missing flags, preview-only,
restricted, bitmap-only and no-subsetting fonts cannot supply retained
outlines. A font used only for removed glyphs needs no embedding rights
check. Local rendering and the explicit raster export do not embed fonts.
Check the font license separately. See Microsoft's
[OpenType embedding flags](https://learn.microsoft.com/en-us/typography/opentype/spec/os2#fstype)
and [font redistribution FAQ](https://learn.microsoft.com/en-us/typography/fonts/font-faq).

The exporter places opaque black markers after removing the affected
content. Removing a marker from the result does not restore that content.
Nested Forms are expanded into individual paints. Stroke tessellation and
curve subdivision can change edges slightly. Font hinting, exact color
rounding, text grouping and object indices can change. Reopen the result
and enumerate its objects again before editing.

Export and rasterization have separate work limits. A page with many
curves or overlapping masks can export successfully while a full-page
render returns `QUANTAPDF_ERROR_UNSUPPORTED`. For visual review, request
smaller regions with `quantapdf_render_page_with_options` and check each
result. The exporter never changes the document to an image to fit a
render budget.

Null inputs, empty requests, invalid indices and invalid or out-of-page
rectangles return `QUANTAPDF_ERROR_ARGUMENT`. Unsupported pages can return
`QUANTAPDF_ERROR_UNSUPPORTED`, including unselected pages. Examples include
text used as a clip, device-dependent zero-width hairlines, knockout
groups in ordinary page content and unsupported mask functions. Native source
budgets apply, with at most 1,024 pages and 256 MiB of intermediate page PDFs.
Malformed inputs and allocation failures propagate their status. Any failure
leaves a supplied output pointer null. There is no automatic raster export.

**Review all pages before sharing.** Mark every occurrence, including
repeated images, overprinted content and other copies. Each region applies
only to its specified location. Content outside them can still be extracted,
including text covered by other paints or drawn in the background color.
The exporter does not detect secrets, validate the meaning of a font's
Unicode map or remove data encoded in retained artwork. Check the rendered
pages, extracted text and surviving resources against the disclosure policy.

### Exporting a redacted image copy

Use `quantapdf_pdf_edit_export_redacted_raster` only when the recipient
should receive an image-only copy. This is a separate export. Normal
snapshots, page extraction and text reflow never invoke it.

```c
quantapdf_status export_review_copy(quantapdf_pdf_edit *edit,
    quantapdf_output **out)
{
    const quantapdf_pdf_redaction regions[] = {
        {0, {36, 122, 316, 207}}, {1, {325, 620, 552, 703}}
    };
    return quantapdf_pdf_edit_export_redacted_raster(edit, regions, 2, 96, out);
}
```

The export borrows 1 to 1,024 regions in displayed page points. It renders
every working page at the requested positive finite DPI. The mask covers
intersecting pixels with an additional one-pixel margin for rounding.
A fresh Composer receives only page sizes and opaque RGB samples. Every
page becomes an image, including pages without masks. No original text,
links, attachments, metadata, form controls or document history are copied.
The input, working edit and all prior snapshots still contain their data.
Save the returned output separately and release it with
`quantapdf_drop_output`. A later ordinary snapshot remains unredacted.

Invalid page indices or nonpositive or out-of-page rectangles return
`QUANTAPDF_ERROR_ARGUMENT`. The native renderer must accept every page.
The same [form and annotation checks](#exporting-a-redacted-native-pdf)
apply before rendering. Render and Composer resource limits apply.
The call returns no output on any failure. Choose DPI to suit the recipient.
For native reopening, each page image must fit the native decoded-image
budget of 1,000,000 pixels.

**Review the exported pages before sharing.** Callers must identify every
occurrence and cover the complete visible content, including overhanging
glyphs and repeated images. Text detection does not identify secrets.
The export cannot remove information outside the selected regions or
prevent inference from surrounding content. For background on the separate
tasks of removing visible and hidden data, see
[Adobe's redaction guide](https://helpx.adobe.com/acrobat/desktop/protect-documents/redact-pdfs/redact.html).

## Build and package

The authoritative compiler/dependency setup is
[the current workflow](../.github/workflows/ci.yml) with
[presets/CI.json](../presets/CI.json). Windows uses LLVM-MinGW; Linux/macOS use
runner Clang. Use the selected platform/triplet and the same build's libraries.

### Slate SDK

Follow the [native toolchain setup](ci.md#slate-builds) and run

```sh
slate exec restore
slate build --preset release
slate install --preset release --target quantapdf --components runtime,dev --prefix build/sdk
```

Use the installed `share/slate/quantapdf/pkg.json` entry in the consuming
project's `libraries` array. Add `quantapdf` to the consuming target's
`private.deps`. The Windows x64 build provides an LLVM-MinGW import library
and stages runtime DLLs in `bin`. Linux and macOS use static libraries.
The `release-tests` preset enables test hooks in a separate build directory.

### CMake SDK

```sh
cmake --preset ci-native
cmake --build --preset ci-native
ctest --preset ci-native --stop-on-failure
cmake --install build/ci-native --prefix stage/sdk
```

There are no installer/consumer test projects or compiler probes. The existing
native setup uses ccache and pinned dependency/download caches with curl-only
external transfers. A native command failure must terminate its script.

The install layout currently contains:

| Location | Contents |
| --- | --- |
| `include/quantapdf/quantapdf.h` | Current public declarations |
| `bin/` and/or `lib/` | Native library/import library; static builds include their required private backend archive |
| `lib/cmake/QuantaPDF/` | Current package config and targets |
| `share/quantapdf/` | Project/dependency notices and SDK notes |

```cmake
find_package(QuantaPDF CONFIG REQUIRED)
target_link_libraries(my_application PRIVATE QuantaPDF::QuantaPDF)
```

These are the current names and layout, and may change with the API. Version
numbers identify a build, not a supported older caller. Package version matching
and the historical v2 export-baseline name are cleanup items under A1. An export
check should describe the current intended header/library pair and be updated
with API changes.

## Page regions and transparency

Use `quantapdf_render_page_with_options` to render an ordered scene at the
requested DPI. A region uses displayed page points after the PDF's own
CropBox, UserUnit and rotation. Its origin is the top left and y increases
downward. The renderer rounds the lower coordinates down and upper coordinates
up on the full page pixel grid, then applies the requested clockwise quarter
turn. Pixels outside the page retain the selected background.

```c
quantapdf_render_options options = {0};
options.dpi = 144.0f;
options.clip_enabled = 1;
options.clip = (quantapdf_rect){12, 18, 112, 68};
options.alpha = 1;
quantapdf_bitmap *tile = NULL;
quantapdf_status status = quantapdf_render_page_with_options(page, &options, &tile);
if (status == QUANTAPDF_OK) {
    /* 200 by 100, 800 bytes per row. Use the bitmap before dropping it. */
    quantapdf_drop_bitmap(tile);
}
```

The default and thumbnails use packed RGB8 on white. With `alpha = 1` the
result is packed, straight RGBA8 on transparent black. Rows run top to bottom.
The bitmap keeps the pixels alive after the page and document close. Data
borrowed through `quantapdf_bitmap_data` expires at `quantapdf_drop_bitmap`.

For ordinary pages, the requested bitmap can contain up to 4,194,304 pixels
(16 MiB for packed RGBA8, excluding temporary storage). With clipping enabled
this limit applies to the region alone. Each page and region dimension is
limited to 1,000,000 pixels. Source page, decoded image, geometry and work
limits still apply. Invalid
rectangles or alpha values return `QUANTAPDF_ERROR_ARGUMENT`. The specialized
TeXample and three-branch kernels still reject region rendering with
`QUANTAPDF_ERROR_UNSUPPORTED`.
Failures leave the bitmap handle null.

## Form XObjects

The page renderer executes ordinary Type 1 Form XObjects at each `Do`.
For example, `q 1 0 0 1 20 30 cm /Logo Do Q` places the named Form at
an offset of 20 by 30 user units before applying its own `/Matrix`.
Its transformed `/BBox` intersects the caller's clip. Nested Forms,
path fills and strokes, images and supported text paint in order.
The caller's pen, selected font, colors, opacity and mask apply on entry.
Changes inside the Form stay local.

An explicit `/Resources` dictionary supplies the Form's named resources.
Older Forms that omit it use the page's effective resources even inside
another Form. Rendering and text and image extraction use the same rule.
See [ISO 32000-2 corrections to §7.8.3](https://pdf-issues.pdfa.org/32000-2-2020/clause07.html)
and [§8.10.2](https://pdf-issues.pdfa.org/32000-2-2020/clause08.html).

The renderer accepts up to 32 nested Forms and charges each invocation
against an 8 MiB total of decoded ordinary Form content per page. Repeated
calls also share the page's paint, glyph and image budgets. Cycles, missing
bounding boxes and unbalanced stacks return `QUANTAPDF_ERROR_FORMAT`.
Form transparency groups, optional content and reference XObjects return
`QUANTAPDF_ERROR_UNSUPPORTED`. Failed calls publish no bitmap.

## WinAnsi TrueType

Pages and ordinary Forms can draw a nonsymbolic simple `/TrueType` font
with an embedded `/FontFile2`. The font needs `/WinAnsiEncoding` as its
Encoding or BaseEncoding, a matching `FirstChar`, `LastChar` and `Widths`
range, and a Microsoft Unicode BMP `cmap` subtable (platform 3, encoding 1,
format 4). Each byte selects a PDF width. Its WinAnsi character selects a
glyph in the font. See [PDF 1.7 §9.6.6.4](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=274).

For example, `BT /F 16 Tf 2 Tw <482048a048> Tj ET` draws three H glyphs.
The two spaces can have different widths even when they use the same
empty outline. Only byte `20` receives the extra two units of word spacing.
`ToUnicode` can change the extracted string without changing the pixels.

An unresolved glyph or a nonsymbolic font requiring a Macintosh encoding returns
`QUANTAPDF_ERROR_UNSUPPORTED`. This simple font path requires an embedded
font. A malformed width range or invalid glyph offset table returns
`QUANTAPDF_ERROR_FORMAT`. A failed render publishes no bitmap.

## Glyph names and Differences

For a simple font with WinAnsi base encoding, `Differences` assigns glyph
names to byte codes. For example, this dictionary maps bytes 72 and 73
to 中 and H, then maps byte 160 to a space.

```pdf
<< /BaseEncoding /WinAnsiEncoding /Differences [72 /uni4E2D /H 160 /space] >>
```

The original byte still selects the PDF width. Only byte 32 gets word
spacing. A new integer starts a new run. Overlapping runs, codes outside
0–255 and a starting code without a name return `QUANTAPDF_ERROR_FORMAT`.
The reader accepts names up to 127 bytes.

For nonsymbolic embedded TrueType, a name mapping to one scalar selects
the Unicode `cmap` glyph first. When that lookup has no mapping, the
renderer looks up the exact original name in a version 1 or 2
[`post` table](https://learn.microsoft.com/en-us/typography/opentype/spec/post).
A malformed selected table fails the render. See
[PDF 1.7 §9.6.6](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=272).

Extraction uses `ToUnicode` when present. Otherwise the reader recognizes
WinAnsi names, standard Macintosh glyph names with Unicode mappings, and
the `uniXXXX` and `uXXXX` forms described by the
[Adobe glyph naming rules](https://github.com/adobe-type-tools/agl-specification).
It supports uppercase hex, multiple four-digit groups after `uni`, four
to six digits after `u`, suffixes such as `A.alt`, and sequences such as
`f_f_i`. All scalars of a sequence share one selection cell. An unknown
component without an authoritative mapping returns
`QUANTAPDF_ERROR_UNSUPPORTED`, even if a custom glyph can be painted.

## Symbolic TrueType

For simple TrueType fonts with an embedded `FontFile2`, the Symbolic flag
in the font descriptor overrides `Encoding`, including `Differences`.
The same lookup applies when the font dictionary omits `Encoding`.
Each original byte selects its own PDF width.

The renderer selects the Microsoft Symbol `cmap` subtable (3, 0) when
present. All its character codes must share one high byte, either `00`,
`F0`, `F1` or `F2`. For example, byte `48` selects `F148` for an `F1`
font. In the absence of (3, 0), the Macintosh (1, 0) subtable uses the
original byte directly. Both paths support [OpenType cmap formats 0, 4
and 6](https://learn.microsoft.com/en-us/typography/opentype/spec/cmap).
See [PDF 1.7 §9.6.6.4](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=275).

A malformed selected table fails with `QUANTAPDF_ERROR_FORMAT`. Unsupported
code ranges and missing glyphs fail with `QUANTAPDF_ERROR_UNSUPPORTED`.
Neither case causes the reader to try another table or font. Without
`ToUnicode` the page can still render, but plain and structured text
extraction return `QUANTAPDF_ERROR_UNSUPPORTED` for these fonts.

## Horizontal CMaps

Type 0 fonts can use `Identity-H`, a horizontal Encoding CMap embedded in
the PDF or a predefined horizontal CMap. The descendant's Adobe collection
must match the encoding. See [PDF 1.7, Table 118](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=281).

| Collection | Predefined horizontal encodings | Windows substitute |
| --- | --- | --- |
| Adobe-GB1 | `GB-EUC-H`, `GBpc-EUC-H`, `GBK-EUC-H`, `GBKp-EUC-H`, `GBK2K-H`, `UniGB-UCS2-H`, `UniGB-UTF16-H` | Microsoft YaHei |
| Adobe-CNS1 | `B5pc-H`, `HKscs-B5-H`, `ETen-B5-H`, `ETenms-B5-H`, `CNS-EUC-H`, `UniCNS-UCS2-H`, `UniCNS-UTF16-H` | Microsoft JhengHei |
| Adobe-Japan1 | `83pv-RKSJ-H`, `90ms-RKSJ-H`, `90msp-RKSJ-H`, `90pv-RKSJ-H`, `Add-RKSJ-H`, `EUC-H`, `Ext-RKSJ-H`, `H`, `UniJIS-UCS2-H`, `UniJIS-UCS2-HW-H`, `UniJIS-UTF16-H` | Yu Gothic |
| Adobe-Korea1 | `KSC-EUC-H`, `KSCms-UHC-H`, `KSCms-UHC-HW-H`, `KSCpc-EUC-H`, `UniKS-UCS2-H`, `UniKS-UTF16-H` | Malgun Gothic |

The Encoding maps the original bytes to CIDs. For example, `<D6D0>` in
`GBK-EUC-H` and `<4E2D>` in `UniGB-UTF16-H` both select CID 4559 (中).
The CID selects the PDF width and the embedded TrueType glyph through
`CIDToGIDMap`. Word spacing applies only to a single byte `20`.
For example, the test font uses `<20>` for a space and `<0020>` for 中.
See [PDF 1.7 §9.7.6](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=288)
and [§9.3.3](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=253).

Rendering uses the font's Encoding even when `ToUnicode` is absent.
When present, `ToUnicode` takes precedence for plain and structured text.
It uses the original bytes. An unmapped code inside its code space yields
U+FFFD. If the entire map is absent, a descendant in the table uses the mapped
CID to look up Unicode, even if a missing glyph changes the displayed CID.
Other collections still require `ToUnicode`. Each source glyph contributes
one advance even when it represents several Unicode scalars. Search uses
the resulting detached cells. See [PDF 1.7 §9.10.2](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=301).

An embedded Encoding or ToUnicode stream can reference a parent stream
of the same kind through `/UseCMap`. The child inherits the code space and
can replace individual mappings, including entries inside a parent range.
For example, an Encoding based on `/Identity-H` can map `<0048>` to CID 6
and leave every other two-byte code unchanged. All encodings above also work
as named Encoding parents. For two-byte CID inputs, a ToUnicode stream can
inherit `/Adobe-GB1-UCS2`, `/Adobe-CNS1-UCS2`, `/Adobe-Japan1-UCS2` or
`/Adobe-Korea1-UCS2`.
See [PDF 1.7 §9.7.5.4](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=286)
and [§9.10.3](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=301).

The reader rejects ambiguous code spaces, truncated codes and inheritance
cycles. It supports up to five CMaps per chain. The
[Adobe mapping data](../THIRD_PARTY.md#adobe-cjk-cmaps) is compiled into the
library. Vertical writing remains unsupported.
See the [mapping and size limits](conformance/native-text.md#refusal-and-work-bounds).

### Installed CJK fonts on Windows

Embedded `CIDFontType2` outlines have priority. On Windows, an unembedded
CID font in one of these four collections can use an installed static TrueType
face. Its descriptor must be present, with no font program and no explicit
CID-to-GID stream. A missing or zero entry in an embedded font's explicit
CID-to-GID stream can also use an installed glyph when no explicit notdef
mapping takes precedence. Corrupt embedded data still fails.

The renderer checks the requested family, then the regional family in the
table if the first family or glyph is absent. It reads the selected face's
tables, including individual TTC members. PDF widths still determine advances.
Lookup requires a single Unicode scalar from the Adobe collection. A missing
substitute, an unknown CID or a sequence requiring multiple scalars returns
`QUANTAPDF_ERROR_UNSUPPORTED` for that installed glyph. The lookup retains
up to 32 family and weight pairs and 64 MiB of font tables per projection.
For consistent results across computers and on other platforms, embed
the required TrueType glyphs. Text extraction never needs an installed font.
When [exporting a redacted native PDF](#exporting-a-redacted-native-pdf),
the exporter embeds new subsets of retained glyphs and checks the
embedding flags of each actual substitute.

## Transformed text

Pages and ordinary Forms can rotate, shear and reflect glyphs from
[WinAnsi](#winansi-truetype) and [symbolic](#symbolic-truetype) TrueType
fonts, as well as embedded `CIDFontType2` fonts
with a [supported horizontal encoding](#horizontal-cmaps). For example, after selecting
the font, `0 1 -1 0 44 12 Tm` places the baseline at (44, 12) and makes
it run upward in PDF user space.

The renderer applies signed font size (`Tf`), horizontal scaling (`Tz`) and
rise (`Ts`) before the text and placement matrices. Glyph advances and
`TJ` adjustments accumulate along the text line. Extraction follows the
signed baseline for word gaps and search geometry. A reflected line keeps
its original character order.

Within one page projection the renderer reuses untransformed outlines by
font resource and glyph ID. Placement, color, clipping and the page command
budget apply to every occurrence. Up to 8,192 points can be retained across
all fonts, with one slot charged for an empty glyph. Larger working sets
use temporary outlines for new glyphs. The cache expires with the projection.

Zero horizontal scale and singular matrices are unsupported when painting
glyphs. The page permits 4 MiB of emitted glyph command payload and
transformed outline coordinates up to ±1,000,000. Exceeding
these limits returns `QUANTAPDF_ERROR_UNSUPPORTED` with no bitmap.

## Text rendering modes

The same horizontal embedded fonts support all eight values of `Tr`. The mode
persists across text objects and follows the graphics state through `q`,
`Q` and ordinary Forms.

At zero font size a show applies character spacing without painting or
adding contours to the clip. Structured text extraction still returns
`QUANTAPDF_ERROR_UNSUPPORTED` for the resulting zero-size cells.

| Mode | At each text show | At `ET` |
| --- | --- | --- |
| `0 Tr` | Fill glyphs with the nonstroking color | Keep the current clip |
| `1 Tr` | Stroke each glyph | Keep the current clip |
| `2 Tr` | Fill then stroke each glyph | Keep the current clip |
| `3 Tr` | Advance without painting. Text remains searchable | Keep the current clip |
| `4 Tr` | Fill glyphs and collect their contours | Intersect with the collected path |
| `5 Tr` | Stroke glyphs and collect their original contours | Intersect with the collected path |
| `6 Tr` | Fill then stroke each glyph and collect its original contours | Intersect with the collected path |
| `7 Tr` | Collect contours without painting | Intersect with the collected path |

Strokes use the current path pen, including its color, line width, dash
pattern, caps and joins. The graphics CTM scales the pen. Font size and
the text matrix scale only the glyph shape. Each glyph finishes painting
before the next one starts in modes 2 and 6, as specified in
[PDF 1.7 §9.3.6](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=254).
The ordinary path limits apply to stroke expansion and sampling.

For example, this stream uses two glyphs from the Roboto fixture to clip
a blue rectangle. The final `Q` restores both the previous clip and mode.

```pdf
q
BT /F 24 Tf 7 Tr 12 20 Td <002d> Tj <004a> Tj ET
0 0 1 rg 0 0 128 64 re f
Q
```

All collected contours in a text object share one nonzero winding test
at `ET`. Subsequent paths, images and text use the resulting clip. See the
[PDF Association operator reference](https://pdfa.org/download-area/cheat-sheets/OperatorsAndOperands.pdf#page=1).
Changing from clipping to nonclipping within that object or supplying an
invalid mode returns `QUANTAPDF_ERROR_FORMAT`. Vertical writing returns
`QUANTAPDF_ERROR_UNSUPPORTED`. Failed renders publish no bitmap.

### Overlapping transparent glyphs

With text knockout enabled (the default), the last glyph covering each
sample replaces earlier glyphs in the same `BT` ... `ET` object. Its
opacity and blend mode apply against the original backdrop. For example,
two coincident strokes at half opacity leave a half-opacity stroke.
Selecting `/TK false` in an ExtGState before `BT` lets separate glyphs
composite in sequence, producing three-quarter opacity in this example.
Changing `/TK` inside a text object returns `QUANTAPDF_ERROR_FORMAT`.
See [PDF 1.7 §9.3.8](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=256).

Within one glyph in modes 2 and 6, the stroke replaces the fill wherever
they overlap, even with `/TK false`. Combined path operations `B`, `B*`,
`b` and `b*` follow the same rule. For example, an inner stroke at zero
opacity reveals the original backdrop. The renderer retains the distinction
between a hard clip, which limits the shape, and a soft mask, which
modulates opacity. See [PDF 1.7 §11.7.4.4](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=365).

## Device colors

Ordinary page scenes keep separate stroking and nonstroking colors. The
nonstroking color applies to path fills, filled text and image stencils.
Both colors and their active spaces survive text objects and follow the
graphics-state stack across `q` and `Q`.

| Device space | Stroke | Fill | Component order |
| --- | --- | --- | --- |
| DeviceGray | `G` | `g` | gray |
| DeviceRGB | `RG` | `rg` | red, green, blue |
| DeviceCMYK | `K` | `k` | cyan, magenta, yellow, black |

`CS` and `cs` select a device space by name or through a `/ColorSpace`
resource alias. Selection resets that color to black. `SC` and `SCN`
set the stroke components in the active space. `sc` and `scn` do the
same for fills. Each component must be finite and in the range 0–1.

For ordinary DeviceCMYK, each output channel is `1 - min(1, ink + black)`
using cyan for red, magenta for green and yellow for blue. Thus
`1 .25 0 .25 K` gives RGB8 (0, 128, 191). The conversion follows the
same rule as CMYK images. Selecting a space replaced by `/DefaultCMYK`,
ICC-based painting and pattern colors remain unsupported. Bitmap output
continues to use RGB8 or straight RGBA8.

## Inline images and stencils

Inline images in ordinary page and Form content use the same native image
decoder, placement and compositing as Image XObjects. qpdf provides the
`BI … ID … EI` tokens. A temporary stream holds one encoded image during
decoding. Device color names and abbreviations take precedence over resource
aliases. Inline Indexed palettes use device bases and byte strings. Named
spaces use the current resource dictionary. See
[PDF 1.7 §8.9.7](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=223).

`quantapdf_extract_images` reports each occurrence in draw order, including
inline images and standalone stencils. For a stencil, `quantapdf_image_get_info`
reports one component at one bit per sample. `quantapdf_image_render` returns
the current nonstroking color with occurrence opacity at the mask's native
resolution. Opaque occurrences use RGB and others use premultiplied RGBA.
The snapshot owns these pixels after the page and document are dropped.
Unsupported stencil paint spaces or image filters fail the entire inventory.
Text extraction consumes inline syntax without decoding pixels.

## Path strokes

Ordinary scenes render `S` and `s` in stream order alongside text, images and
fills. `B`, `B*`, `b` and `b*` fill first and stroke second. Lowercase operators
close the last subpath. An implicit closure for filling leaves open stroke
endpoints intact. A clip established with `W n` or `W* n` applies to both paints.

The pen supports the three [device colors](#device-colors), butt, round and square caps,
miter, round and bevel joins, miter limits and dash patterns. The
graphics state saves these settings across `q` and `Q` and text objects.
The stroking opacity `/CA` is independent of the fill opacity `/ca`.
Points keep their construction transforms. The pen uses the transform in
effect at paint time, including page rotation and UserUnit. A zero-width
hairline is one device pixel wide, including under nonuniform scaling or
shear. Positive widths can be subpixel.

Dash lengths are measured in the pen's user space. The phase continues
across lines, cubic Béziers (`c`, `v`, `y`) and the closing edge. Each
`m` restarts the pattern. A dash crossing a vertex uses the line join.
Caps follow the curve tangent at a dash endpoint, including zero-length
dashes. For example, `[6.5 30] 0 d 2 4 m 6 4 10 8 10 16 c S` strokes the
first half of this curve's parameter interval, ending at (7.5, 7).

The C11 compiler expands each stroke into a single nonzero-winding coverage
test. Its per-stroke limits include 1,024 input commands, 64 dash entries,
widths up to 2,048 user units and miter limits up to 1,000. Curve
subdivision is limited to 16 levels. Ordinary page scenes share a limit
of 65,536 flattened edges. The raster work budget per request is
`max(8,000,000, 64 × width × height)` using the requested bitmap dimensions.
All draws share that budget. Wide fills can reuse scanline crossings for
vector clips and soft masks. The renderer keeps individual samples through
clipping and mask compositing, then combines them into pixels. Each block
draws from the same request budget. Repeated overpainting or complex
clipping can still exhaust it even when the bitmap fits. The edge buffer
starts at 512 entries and grows only when a draw or clip needs more.
Each stroke permits 65,536 steps for dash measurement and transitions.
Exceeding these limits, singular pens, interior stationary points,
some degenerate joins and strokes inside soft-mask groups return
`QUANTAPDF_ERROR_UNSUPPORTED` with no bitmap.

## Scope and evidence

Native rendering currently implements selected Source/IR/raster profiles.
General content, font, image, composite-graphics and document-operation gaps are
listed in [A1–A7](native-feature-plan.md). Old private function versions are not
separate products or compatibility levels to preserve.

Current platform CI runs the in-tree native suite. It does not automatically
execute the legacy full SDK suite or produce released SDK packages. A7 migrates
relevant tests to the current API and verifies the actual artifacts promised by
the release. Official non-C bindings and parallel worker/service frameworks
remain later work, not prerequisites for ordinary PDF operations.

# Native plain-text observations

`quantapdf_extract_text` uses bounded source-content interpretation and the
structure provider. The plain-text path does not open or call PDFium, and its
former PDFium entry point is deleted. The C11 signature and caller-owned,
NUL-terminated UTF-8 allocation remain unchanged. An empty page returns an
allocated empty string. Returned bytes survive page/document destruction.

## Admitted interpretation

- Type1 and TrueType simple fonts, direct or indirect resource dictionaries,
  WinAnsi characters (including PDF bullet, space and hyphen aliases) and the
  printable ASCII part of StandardEncoding
  (including its curly quote positions). Symbol/ZapfDingbats require ToUnicode.
  [Differences](../native-sdk.md#glyph-names-and-differences) uses the
  original byte's Widths entry or, for Core 14 without an explicit width,
  the metric of the remapped WinAnsi character. Extended StandardEncoding
  and unresolved glyph names require an authoritative mapping.
- For a simple TrueType font marked Symbolic or lacking Encoding, extraction
  requires ToUnicode. Its original bytes select both Unicode and PDF widths.
  The font's private symbol range is used solely for [glyph rendering](../native-sdk.md#symbolic-truetype).
- ToUnicode with one- to four-byte codes, codespacerange, bfchar and
  bfrange, including array destinations, UTF-16BE surrogate pairs and mappings
  containing multiple Unicode scalars. Source codes outside the declared code
  space are malformed. An unmapped code inside that space produces U+FFFD;
  this also preserves Composer clusters whose continuation glyph has no
  separate mapping. It never guesses Unicode from a CID or glyph ID.
- Horizontal Type0 fonts with Identity-H, an embedded Encoding CMap or one of
  [31 predefined CJK encodings](../native-sdk.md#horizontal-cmaps),
  CIDFontType0/CIDFontType2 descendants and DW/W advances. An Encoding CMap
  can mix code lengths. The original bytes select a ToUnicode entry while
  the displayed CID selects the width. Only the one-byte
  code 32 receives word spacing. Simple font Widths/MissingWidth
  and the existing Core14 AFM widths drive source-glyph advances. A ligature's
  full Unicode sequence is emitted together, with one advance per source glyph.
- When a Type0 font lacks ToUnicode, extraction requires a descendant with
  registry `Adobe`, ordering `GB1`, `CNS1`, `Japan1` or `Korea1` and a nonnegative integer supplement.
  The mapped CID selects the [collection's Unicode sequence](../../THIRD_PARTY.md#adobe-cjk-cmaps)
  before any missing-glyph substitution. Unmapped CIDs yield U+FFFD.
  Missing entries in an explicit ToUnicode still yield U+FFFD, and malformed
  ToUnicode data still fails extraction. See [PDF 1.7 §9.10.2](https://pdf-lib.js.org/assets/with_large_page_count.pdf#page=301).
- An embedded Encoding may identify another Encoding stream, `/Identity-H`
  or a supported predefined horizontal encoding in `/UseCMap`. A ToUnicode
  stream may identify another ToUnicode stream or the UCS2 map of a supported collection.
  The base defines the code space. More specific maps can override individual
  entries in the CID, notdef and Unicode mappings independently. An explicit
  CID with no glyph selects the effective notdef mapping, then CID 0.
  [Windows CJK substitution](../native-sdk.md#installed-cjk-fonts-on-windows)
  preserves the original CID width when filling a missing glyph without an explicit notdef.
  See [Adobe Technical Note 5014, Example 14](https://adobe-type-tools.github.io/font-tech-notes/pdfs/5014.CIDFont_Spec.pdf#page=56).
- BT/ET, Tf, Tm, Td/TD/T*, Tj/TJ, quote operators, character/word spacing,
  horizontal scale, rise and leading. q/Q restores text parameters and CTM,
  while text/line matrices retain their PDF text-object lifetime.
- Multiple content streams, inherited page resources, nested Form XObjects,
  local font resources and Form matrices. ExtGState Font is supported.
  Image XObjects and inline data contribute no text. The reader checks
  `BI … ID … EI` syntax and resumes with the same text state after the image.
  Parser streams belong to a temporary QPDF, never the source document.

Output follows source operator order. Across emitted source glyphs, a baseline
change exceeding half the larger font height (minimum 0.1 source units), or
a direction change with dot product below 0.95, inserts CRLF. A forward gap
exceeding one fifth of that height (minimum 0.1 units) inserts a space unless
one is already present. This is deterministic plain-text whitespace inference,
not reading-order reconstruction or byte-for-byte PDFium whitespace emulation.
Page rotation/UserUnit do not change text order. Structured text and search now use the
[same interpreter with detached loose selection cells](native-structured-text.md).
Neither observation claims glyph ink bounds, bidi, shaping or vertical writing.

## Refusal and work bounds

Unsupported font types, unknown predefined composite encodings,
codes longer than four bytes, vertical writing, executable CMap control flow,
ActualText replacement spans and unknown content operators fail explicitly.
The optional `/Name usecmap` instruction must precede the mapping sections and
match the parent identified by the stream dictionary. The reader never looks
up external resources by name. It rejects inheritance cycles, code space
redeclarations, duplicate entries within the same mapping in one stream,
invalid UTF-16, NUL mappings, overlapping code spaces, malformed text/graphics
state and cyclic Forms. Failure returns no partial string and never invokes PDFium.

Each extraction allows 8 MiB of cumulative decoded content (including repeated
Forms and stream separators), 8 MiB of output UTF-8, 8 MiB of aggregate decoded
font data, 1 MiB per CMap stream, 256 fonts and 131,072 retained mapping/width
entries. Each Encoding or ToUnicode chain permits five levels including its
base, 256 code-space ranges, 65,536 expanded mappings including overridden
entries and 200,000 outer lexer visits. Each predefined base consumes one
level and no expanded mappings. Each destination permits 32 UTF-16 code
units. Content permits 1,000,000
operator/operand/glyph visits, 1,024 streams per content list, 100,000 TJ array
items, 32 Form levels, 128 graphics saves/marked-content levels and 16 filters.
A singular text baseline is rejected. These are projection limits, not quotas
for every allocation internal to qpdf. Lossless decoding is capacity checked
while streaming, before appending decoder output.

## Verification

`quantapdf.native_glyph_names` checks glyph selection by Unicode and
exact PostScript names, Core 14 metrics, multi-scalar extraction and
search cells. It rejects overlapping runs and malformed font tables.
`quantapdf.native_symbol_ttf` checks Microsoft Symbol and Macintosh byte
maps, including disagreeing subtables, mixed high bytes, and missing
ToUnicode. It checks pixels separately from search positions on pages
and in Forms.
`quantapdf.native_winansi_ttf` checks byte widths and word spacing when
different bytes share an empty outline. It also checks a PDF whose
`ToUnicode` maps H to 中, with separate pixel and search expectations.
`quantapdf.native_cjk` exercises mixed code lengths, leading zeroes,
CID ranges, Unicode sequences, missing glyphs, word spacing and search cells
in qpdf-authored PDFs. `quantapdf.native_cjk_oom` exercises bounded publication
after CMap, outline and cache allocation failures. It checks repeated
GIDs with different CID widths and the per-occurrence command limit.
`quantapdf.native_gb1` checks the seven encodings with independent grid
pixels, text and search coordinates, including four-byte codes, supplement 6,
notdef advances, inherited CMaps and explicit ToUnicode precedence.
`quantapdf.native_cjk_collections` checks the other 24 encodings, a Japanese
variation sequence, a Korean multi-character mapping and mismatched collections.
`quantapdf.native_installed_cjk` on Windows uses a process-private QuantaGrid
font to verify both unembedded descendant types, a missing GID, PDF advances
and errors from damaged or unsupported embedded programs.
`quantapdf.native_public_ttf`
checks Identity-H with and without ToUnicode. These tests share the public
renderer and text observation endpoints.

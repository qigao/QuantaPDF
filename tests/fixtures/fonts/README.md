# Font fixtures

`QuantaGrid.ttf` is an original test font with seven glyphs including
`.notdef`, space, H and 中、国、一、丁. The 16-unit grid gives the native CMap
tests exact pixel boundaries. The PDF fixture strips the font's Unicode
table and uses a separate CID-to-glyph map. To regenerate the font from the
repository root, run `python tools/qualification/native_cjk_font.py` with
fontTools 4.51.0. The native test suite reads the checked-in file directly.
The same generator authors `QuantaGridEdit.ttf` for editable subset tests
with OS/2 fsType 8. The original QuantaGrid face uses preview and print
permissions (4) and serves as the negative control.

`Roboto-Regular.ttf` is copied byte-for-byte from
`googlefonts/roboto-2/src/hinted/Roboto-Regular.ttf`.

- Upstream repository: https://github.com/googlefonts/roboto-2
- Upstream blob SHA: `ddee473e02035bfce6244746d5d2a281616f7ff8`
- License: Apache License 2.0 (see `LICENSE-Roboto.txt`)
- Purpose: tests only; the font is not installed or shipped as a QuantaPDF runtime dependency.

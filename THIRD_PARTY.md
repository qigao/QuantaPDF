# Third-party components

The native runtime uses pinned qpdf, zlib and JPEG codec packages.
QuantaPDF renders pages with its own C11 rasterizer.

On Windows the Slate SDK includes the LLVM-MinGW C++ and unwind libraries.
The toolchain's notice is installed at `share/quantapdf/licenses/llvm/LICENSE.TXT`.

## qpdf

- Version: `12.4.0`
- Upstream: <https://github.com/qpdf/qpdf>
- Package source: vcpkg baseline
  `f74a2eade17a628413746557d04db25ccf6e76f9`
- License: Apache License 2.0 or Artistic License 2.0
- Initial feature boundary: no optional OpenSSL, GnuTLS, or Zopfli feature

## libjpeg-turbo

- Version: `3.2.0`
- Upstream: <https://github.com/libjpeg-turbo/libjpeg-turbo>
- Package source: transitive qpdf dependency from vcpkg baseline
  `f74a2eade17a628413746557d04db25ccf6e76f9`
- License: IJG License and Modified (3-clause) BSD License
- Direct behavior boundary: Composer validates baseline JPEG input through the
  libjpeg decompression API without retaining decoded samples; qpdf `Pl_DCT`
  provides the existing private JPEG encoding path. No second JPEG
  implementation is added.
- Redistribution: binary installs copy the vcpkg-provided
  `share/libjpeg-turbo/copyright` notice to
  `share/quantapdf/licenses/libjpeg-turbo/copyright`, including the required
  IJG acknowledgement

The qpdf and installed libjpeg-turbo copyright files are the authoritative
redistribution notices for these private dependencies.

## Test documents

The native tests read third-party PDFs from the
[external corpus](tests/external_source_corpus/manifest.json). The manifest
records each source, license and file hash. The original notices, including
the [BSD notice](tests/external_source_corpus/PDFIUM-BSD-NOTICE.txt), apply
to those fixtures. The SDK excludes the test documents.

The [intersecting rings](https://texample.net/intersecting-rings/) test
document by Dominique Wuertz was published by TeXample under
[CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/).

## Adobe CJK CMaps

The runtime contains numeric tables derived from these Adobe resources.

- [Adobe-GB1 encodings](https://github.com/adobe-type-tools/cmap-resources/tree/f5cf3bca7fdfeaceb77aa82847e974f2306c20b4/Adobe-GB1-6/CMap)
  include GB-EUC-H 9.006, GBpc-EUC-H 9.006, GBK-EUC-H 11.006, GBKp-EUC-H
  1.005, GBK2K-H 1.009, UniGB-UCS2-H 12.006 and UniGB-UTF16-H 1.018.
- [Adobe-GB1-UCS2 9.000](https://github.com/adobe-type-tools/mapping-resources-pdf/blob/2dd5e53fb74a01718b9dfd448a0d1cce6fff2aa5/pdf2unicode/Adobe-GB1-UCS2)
  supplies the CID-to-Unicode mappings through supplement 5.
- [Adobe-GB1-6 cid2code.txt, 2023-09-21](https://github.com/adobe-type-tools/cmap-resources/blob/f5cf3bca7fdfeaceb77aa82847e974f2306c20b4/Adobe-GB1-6/cid2code.txt)
  supplies the 288 additional Unicode values for supplement 6.

- Horizontal [Adobe-CNS1-7](https://github.com/adobe-type-tools/cmap-resources/tree/f5cf3bca7fdfeaceb77aa82847e974f2306c20b4/Adobe-CNS1-7/CMap),
  [Adobe-Japan1-7](https://github.com/adobe-type-tools/cmap-resources/tree/f5cf3bca7fdfeaceb77aa82847e974f2306c20b4/Adobe-Japan1-7/CMap)
  and [Adobe-Korea1-2](https://github.com/adobe-type-tools/cmap-resources/tree/f5cf3bca7fdfeaceb77aa82847e974f2306c20b4/Adobe-Korea1-2/CMap)
  encodings listed in the [SDK manual](docs/native-sdk.md#horizontal-cmaps).
  The [PDF Unicode resources](https://github.com/adobe-type-tools/mapping-resources-pdf/tree/2dd5e53fb74a01718b9dfd448a0d1cce6fff2aa5/pdf2unicode)
  supply Adobe-CNS1-UCS2, Adobe-Japan1-UCS2 and Adobe-Korea1-UCS2.

`tools/qualification/native_cjk_cmaps.py` checks the original SHA-256 values
and converts the code spaces, notdef ranges, character mappings and UTF-16BE
destinations into shared blocks, indexed values and ranges in
`src/backend/adobe_cjk_data.inc`. The original CMap programs are not shipped.

Copyright 1990-2019 Adobe. All rights reserved.

Copyright 1990-2020 Adobe. All rights reserved.

Copyright 1990-2022 Adobe. All rights reserved.

Copyright 1990-2023 Adobe. All rights reserved.

Redistribution and use in source and binary forms, with or
without modification, are permitted provided that the
following conditions are met:

Redistributions of source code must retain the above
copyright notice, this list of conditions and the following
disclaimer.

Redistributions in binary form must reproduce the above
copyright notice, this list of conditions and the following
disclaimer in the documentation and/or other materials
provided with the distribution.

Neither the name of Adobe nor the names of its contributors
may be used to endorse or promote products derived from
this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND
CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR
OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

## Adobe Core 14 font metrics

- Source: Adobe Font Metrics files for the 14 PDF Core Fonts, distributed by
  Matplotlib in `mpl-data/fonts/pdfcorefonts`
- Use: numeric advance-width tables for Composer Base 14 text layout and
  ascender/descender metrics for native loose text-selection cells
- License: the AFM files and accompanying notice permit use, copying,
  modification, and distribution for any purpose without charge, provided the
  copyright notices are retained. QuantaPDF derives numeric metrics only and
  does not redistribute the AFM files.

Copyright (c) 1985, 1987, 1989, 1990, 1997 Adobe Systems Incorporated. All
Rights Reserved.

The generated tables in `src/backend/base14_metrics.h` are prominently marked
as derived from, and therefore modified from, the source AFM data.

> This file and the 14 PostScript(R) AFM files it accompanies may be used,
> copied, and distributed for any purpose and without charge, with or without
> modification, provided that all copyright notices are retained; that the AFM
> files are not distributed without this file; that all modifications to this
> file or any of the AFM files are prominently noted in the modified file(s);
> and that this paragraph is not modified. Adobe Systems has no responsibility
> or obligation to support the use of the AFM files.

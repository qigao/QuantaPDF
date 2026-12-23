#ifndef QUANTAPDF_BACKEND_QPDF_REDACT_H
#define QUANTAPDF_BACKEND_QPDF_REDACT_H

#include "qpdf_document_internal.h"
#include "qpdf_page_ir.h"
#include "ttf_font.h"
#include <tuple>

namespace quantapdf::detail {
inline bool overlaps(quantapdf_rect a,quantapdf_rect b)
{
    return a.x0<b.x1 && a.x1>b.x0 && a.y0<b.y1 && a.y1>b.y0;
}

struct retained_glyph {
    quantapdf_rect ink;
    quantapdf_affine_transform em;
    quantapdf_composer_font_id face;
    quantapdf_composer_glyph glyph;
    std::string text;
};

struct retained_face {
    uint16_t units,fs_type;
    int16_t ascent,descent;
    std::map<std::tuple<uint16_t,uint32_t,uint16_t>,uint16_t> ids;
    std::vector<rebuilt_glyph> glyphs;
};

struct redaction_page {
    quantapdf_qpdf_page_geometry geometry{};
    std::vector<quantapdf_rect> regions;
    std::vector<std::vector<retained_glyph>> runs;
    std::vector<retained_face> faces;
    size_t remaining_points=262144u;
    size_t remaining_glyphs=262144u;
};

quantapdf_status read_redaction_page(QPDF& pdf,int page_index,
    const quantapdf_qpdf_page_limits& limits,redaction_page& page,quantapdf_ir& ir);
}
#endif

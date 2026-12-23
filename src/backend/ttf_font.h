#ifndef QUANTAPDF_BACKEND_TTF_FONT_H
#define QUANTAPDF_BACKEND_TTF_FONT_H

#include <stddef.h>

#include <quantapdf/quantapdf.h>

#ifdef __cplusplus
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace quantapdf::detail {

enum class sfnt_outline_kind {
    true_type,
    cff,
    cff2
};

/* PDF CID fonts supply their own glyph IDs. Simple fonts select a
 * Unicode or symbol subtable according to the PDF font dictionary. */
enum class ttf_mapping { unicode, pdf_cid, pdf_winansi, pdf_symbolic };

struct ttf_outline_point { double x,y; bool on_curve; };
using ttf_outline_contour=std::vector<ttf_outline_point>;

struct rebuilt_glyph {
    std::vector<ttf_outline_contour> contours;
    uint16_t advance;
    uint32_t scalar;
};

// Construct a new, unhinted font from retained contours only. There is
// intentionally no source font byte stream in this interface.
quantapdf_status build_outline_font(size_t serial,uint16_t fs_type,uint16_t units,int16_t ascent,int16_t descent,
    std::span<const rebuilt_glyph> glyphs,std::vector<unsigned char>& out);

/* Both tables borrow the face's immutable font program. After one full
 * validation, a GID below num_glyphs selects a slice in O(1) space/time. */
struct ttf_glyph_index {
    unsigned char const* loca = nullptr;
    unsigned char const* glyf = nullptr;
    size_t stride = 0u;

    uint32_t offset(size_t i) const;
    std::span<unsigned char const> glyph(size_t gid) const;
};

struct ttf_font_face {
    unsigned char const* data = nullptr;
    sfnt_outline_kind outline_kind = sfnt_outline_kind::true_type;
    size_t size = 0u;
    uint16_t units_per_em = 0u;
    // Missing OS/2 permissions do not authorize new editable subsets.
    uint16_t fs_type = UINT16_MAX;
    bool editable_subset_allowed() const {return fs_type==0u || fs_type==8u;}
    uint16_t num_glyphs = 0u;
    uint16_t num_h_metrics = 0u;
    size_t hmtx_offset = 0u;
    size_t hmtx_size = 0u;
    size_t cmap_offset = 0u;
    size_t cmap_size = 0u;
    uint16_t cmap_format = 0u;
    uint16_t symbol_prefix = 0u;
    int16_t bbox[4] = {};
    double ascent = 0.0;
    double descent = 0.0;
    double cap_height = 0.0;
    double italic_angle = 0.0;
    double stem_v = 80.0;
    int flags = 32;
    std::string postscript_name;

    static quantapdf_status parse(
        unsigned char const* data,
        size_t size,
        ttf_font_face* out,
        ttf_mapping mapping = ttf_mapping::unicode);
    // For a selected installed face, including one member of a TTC.
    // Borrows the table storage for glyph_for and outline_for only.
    static quantapdf_status from_outline_tables(
        std::span<const unsigned char> head, std::span<const unsigned char> maxp,
        std::span<const unsigned char> cmap, std::span<const unsigned char> loca,
        std::span<const unsigned char> glyf, ttf_font_face* out);
    // Symbol fonts take the original PDF byte, other cmaps take Unicode.
    uint16_t glyph_for(uint32_t codepoint) const;
    // Resolve only the supplied names. Zero denotes an absent/unnamed glyph.
    quantapdf_status post_glyphs(std::map<std::string_view,uint16_t>& wanted) const;
    int width_for(uint16_t glyph) const;
    /* The first outline request initializes the face-local index.
     * Unhinted glyf outlines, with bounded XY-positioned composite expansion.
     * No font bytecode, system-font lookup or replacement outline is used. */
    quantapdf_status outline_for(uint16_t glyph,
        std::vector<ttf_outline_contour> *out,size_t max_points=8192u);
private:
    ttf_glyph_index index;
    std::span<unsigned char const> post_table;
};

quantapdf_status decode_utf8_codepoints(
    char const* text,
    std::vector<uint32_t>* out);

/* Standalone Unicode programs need cmap; PDF CIDFontType2 FontFile2
 * programs obtain character mapping from the PDF and must omit cmap. */
enum class ttf_subset_purpose { unicode, cid_font_file2 };

quantapdf_status subset_true_type_font(
    ttf_font_face const& face,
    std::map<uint16_t, uint32_t> const& used_glyphs,
    std::vector<unsigned char>* out_font,
    ttf_subset_purpose purpose = ttf_subset_purpose::unicode);


} // namespace quantapdf::detail
#endif

#ifdef __cplusplus
extern "C" {
#endif

quantapdf_status quantapdf_ttf_validate(
    const unsigned char *data,
    size_t size);

quantapdf_status quantapdf_ttf_validate_text(
    const unsigned char *data,
    size_t size,
    const char *text_utf8);

quantapdf_status quantapdf_ttf_glyph_count(
    const unsigned char *data,
    size_t size,
    uint32_t *out_glyph_count);

#ifdef __cplusplus
}
#endif

#endif

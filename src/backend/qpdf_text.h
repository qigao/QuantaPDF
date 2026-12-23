#ifndef QUANTAPDF_QPDF_TEXT_H
#define QUANTAPDF_QPDF_TEXT_H

#include <quantapdf/quantapdf.h>

#ifdef __cplusplus
#include "qpdf_device_color.h"
#include <qpdf/QPDFObjectHandle.hh>
#include <array>
#include <memory>
#include <string>
#include <vector>
struct quantapdf_qpdf_paint_index;
namespace quantapdf::detail {
struct redaction_page;
struct source_outline_glyph { std::vector<quantapdf_composer_path_command> commands; };
struct source_outline_paint {
    std::vector<source_outline_glyph> glyphs; uint32_t argb;
    bool merge_glyph_coverage;
};
struct source_stroke_state {
    device_color color;
    double width=1.0,miter=10.0,opacity=1.0;
    int cap=0,join=0;
    std::vector<float> dash;
    float phase=0.0f;
};
struct source_text_seed {
    std::array<double,6> ctm;
    device_color fill;
    /* Frozen Clip and alpha-group coverage at the original BT handoff.
     * Ordinary extraction leaves both identities zero. */
    quantapdf_composer_clip_id clip_id=0u,mask_clip_id=0u;
    double opacity=1.0;
    quantapdf_composer_blend_mode blend=QUANTAPDF_COMPOSER_BLEND_NORMAL;
    bool text_knockout=true;
    source_stroke_state pen{};
};
/* Page-scene callbacks on the original qpdf token stream. Fonts and
 * contours use the existing interpreter; qpdf/font owners do not escape. */
struct source_mixed_callbacks {
    void *user=nullptr;
    quantapdf_status (*on_text)(void*,quantapdf_composer_clip_id,quantapdf_composer_clip_id,
        double,quantapdf_composer_blend_mode)=nullptr;
    // A Form invokes the same interpreter with a fresh graphics stack.
    // Each resource lookup uses the dictionary of the invoking stream.
    quantapdf_status (*on_image)(void*,QPDFObjectHandle resources,QPDFObjectHandle,
        const std::array<double,6>&,const std::array<double,3>&,
        quantapdf_composer_clip_id,quantapdf_composer_clip_id,double,quantapdf_composer_blend_mode)=nullptr;
    quantapdf_status (*on_gs)(void*,QPDFObjectHandle resources,QPDFObjectHandle,const std::array<double,6>&,
        quantapdf_composer_clip_id*,double*,double*,quantapdf_composer_blend_mode*,bool*)=nullptr;
    /* Ordinary page paths retain one owner across BT. Operands are passed
     * directly once; the page reader freezes the supplied current state and
     * checks that BT does not enter an unfinished path object. */
    quantapdf_status (*on_path)(void*,QPDFObjectHandle resources,const std::string&,
        const std::vector<QPDFObjectHandle>&,source_text_seed&,
        quantapdf_composer_clip_id *after)=nullptr;
    quantapdf_status (*on_form)(void*,QPDFObjectHandle dict,QPDFObjectHandle& resources,
        std::array<double,6>& ctm,quantapdf_composer_clip_id& clip)=nullptr;
    quantapdf_status (*on_form_size)(void*,size_t)=nullptr;
    quantapdf_status (*on_boundary)(void*)=nullptr;
    // ET transfers the compound path to the page, intersecting the current Clip.
    quantapdf_status (*on_text_clip)(void*,std::vector<quantapdf_composer_path_command>&&,
        quantapdf_composer_clip_id&)=nullptr;
    quantapdf_status (*on_text_stroke)(void*,std::vector<quantapdf_composer_path_command>&&,
        const std::array<double,6>&,const source_stroke_state&,quantapdf_composer_clip_id,
        quantapdf_composer_clip_id,quantapdf_composer_blend_mode)=nullptr;
    void (*on_knockout)(void*,size_t count)=nullptr;
    quantapdf_qpdf_paint_index *form_index=nullptr;
    size_t (*paint_count)(void*)=nullptr;
    redaction_page* redaction=nullptr;
};
/* Reuses the existing observation interpreter on the SAME token callback
 * stream. It never parses/reopens source bytes or returns font/QPDF owners.
 * Glyph contours alone subtract the original visible viewport origin;
 * graphics-state CTMs passed to path/image callbacks stay in PDF space.
 * swap_axes selects the future page Y axis for monotone quadratic pieces;
 * the page owner applies Rotate/UserUnit to every staged paint together.
 * The caller supplies an empty owner; construction failures preserve their
 * status and leave it empty, just like consume/finish. */
class source_text_outlines {
public:
    virtual ~source_text_outlines()=default;
    virtual quantapdf_status consume(QPDFObjectHandle)=0;
    virtual quantapdf_status draw_form(QPDFObjectHandle)=0;
    virtual quantapdf_status finish()=0;
    virtual const std::vector<source_outline_paint>& paints() const=0;
};
quantapdf_status make_source_text_outlines(
    QPDFObjectHandle resources,double viewport_left,double viewport_bottom,
    double page_height,bool swap_axes,source_text_seed initial,
    const std::vector<source_text_seed>& saved,
    source_mixed_callbacks callbacks,std::unique_ptr<source_text_outlines>& out);
}

/* Common conversion/copy body for an already admitted string. Outputs must be
 * non-NULL and reset by the caller. May throw; each C boundary translates its
 * existing provider exceptions. No raw-byte copy is added to document reads. */
quantapdf_status quantapdf_qpdf_copy_text(QPDFObjectHandle value,
    char **out_utf8, size_t *out_size);
extern "C" {
#endif
/* Synchronously borrows explicit PDF string bytes, including embedded NULs.
 * Uses the existing QPDF text-string conversion semantics. Success owns a
 * malloc-allocated, NUL-terminated result (including empty strings); caller
 * releases with quantapdf_free. Failures clear both outputs; no C++ exceptions. */
quantapdf_status quantapdf_qpdf_decode_text(const unsigned char *data, size_t size,
    char **out_utf8, size_t *out_size);
#ifdef __cplusplus
}
#endif
#endif

#ifndef QUANTAPDF_QPDF_PAGE_IR_H
#define QUANTAPDF_QPDF_PAGE_IR_H
#include "ir/ir.h"
#include "backend/qpdf_document.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Page work budgets; the already opened Document owns file parsing/authentication.
 * These limits describe actual content/IR work, never a source API version. */
typedef struct quantapdf_qpdf_page_limits {
    size_t max_content_bytes;
    size_t max_content_streams;
    size_t max_operations;
    size_t max_page_pixels;
    size_t max_source_pixels;
    size_t max_drawn_pixels;
    size_t max_parent_steps;
} quantapdf_qpdf_page_limits;
/* Borrow the selected opened/decrypted page synchronously. Success publishes
 * independently owned IR, including Clip commands, decoded images and font
 * geometry. Clip definitions retain all parsed contours and winding rules;
 * command storage is dynamic and raster work uses the caller's actual budgets.
 * Ordinary Fill preserves closed-path current points and zero-area subpaths;
 * empty f/f* has no retained paint. Endpoints and controls may cross the
 * viewport within the finite C11 coordinate envelope. All ordinary path
 * endpoints and controls use it. Text forwards operands to the same page owner
 * and does not copy Fill prefixes or impose a glyph-command quota on Fill.
 * W/W* definitions use that owner before or after Text; each definition owns
 * its path and parent identity, and each paint keeps its actual current Clip.
 * Publication prunes unobserved definitions and owns the resulting graph.
 * C11 Scene currently retains its four-leaf graph limit independently.
 * Caller disposes it with quantapdf_ir_dispose. Failure publishes empty IR. */
quantapdf_status quantapdf_qpdf_page_to_ir(
    quantapdf_qpdf_document *document,size_t page_index,
    const quantapdf_qpdf_page_limits *limits,quantapdf_ir *out_ir);
/* Borrow the edit. The caller owns the IR and the optional independent index.
 * The index contains only numeric occurrence and parent references. */
struct quantapdf_qpdf_edit;
typedef struct quantapdf_qpdf_paint_index quantapdf_qpdf_paint_index;
quantapdf_status quantapdf_qpdf_edit_page_to_ir(
    struct quantapdf_qpdf_edit *edit,int page_index,
    const quantapdf_qpdf_page_limits *limits,quantapdf_ir *out_ir,
    int nested,quantapdf_qpdf_paint_index **out_index);
void quantapdf_qpdf_paint_path(const quantapdf_qpdf_paint_index *index,
    size_t operation,quantapdf_page_object_path *out_path);
void quantapdf_qpdf_drop_paint_index(quantapdf_qpdf_paint_index *index);
#ifdef __cplusplus
}
#include <memory>
#include <vector>
class QPDFObjectHandle;
inline constexpr size_t quantapdf_edit_max_bytes=8u*1024u*1024u;
inline constexpr int quantapdf_edit_max_streams=1024;

/* A single operator can append several IR paints. The parent links share
 * one prefix for all paints belonging to the same Form invocation. */
struct quantapdf_qpdf_paint_index {
    struct owner {size_t index,parent;};
    virtual ~quantapdf_qpdf_paint_index()=default;
    virtual void observe(QPDFObjectHandle token,size_t paints)=0;
    virtual void enter(QPDFObjectHandle resources)=0;
    virtual void leave()=0;
    virtual void finish()=0;
    std::vector<owner> owners,parents;
    bool nested=false;
};
std::unique_ptr<quantapdf_qpdf_paint_index> quantapdf_qpdf_make_paint_index(
    QPDFObjectHandle resources);
#endif
#endif

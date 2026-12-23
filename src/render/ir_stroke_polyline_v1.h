#ifndef QUANTAPDF_IR_STROKE_POLYLINE_V1_H
#define QUANTAPDF_IR_STROKE_POLYLINE_V1_H

#include "render/ir_raster_v1.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Detached, bounded user-space outline for opaque linear and cubic strokes.
 * MOVE/LINE/CUBIC/CLOSE, positive width, butt/square/round caps, miter/bevel/round joins.
 * Nonnegative, not-all-zero dash arrays (<=64 items), odd repetition/phase.
 * Dashes follow user-space arc length, restarting at each MOVE. Zero dashes
 * use directed caps. Cubic pieces use bounded normal strips. Only authored
 * vertices can join. This detached entry rejects hairlines and alpha.
 * The fill preserves the authored affine transform; callers borrow it
 * synchronously and dispose commands after sampling. Source/output must not
 * alias. Dispose earlier successful output before reuse; failure zeroes output. */
quantapdf_status quantapdf_ir_stroke_polyline_outline_v1(
    const quantapdf_composer_path_operation *source, size_t max_edges,
    quantapdf_composer_path_operation *out_fill);
/* Curve detail accounts for the final FIT plan and authored transform. The
 * fill stays in user space; sample with this same plan. Round chord error
 * <=1/64 px, cubic strip error <=1/32 px, float error <=1/128 px. */
quantapdf_status quantapdf_ir_stroke_polyline_outline_v1_planned(
    const quantapdf_composer_path_operation *source,size_t max_edges,
    const quantapdf_native_device_plan *plan,quantapdf_composer_path_operation *out_fill);
void quantapdf_ir_stroke_polyline_dispose_v1(
    quantapdf_composer_path_operation *fill);

/* Physical Scene compilation borrows one reusable buffer. The fill is a view
 * into scratch, invalidated by the next call. Never dispose this view. */
size_t quantapdf_ir_stroke_scratch_bytes_v1(void);
quantapdf_status quantapdf_ir_stroke_scene_v1(
    const quantapdf_composer_path_operation *source,size_t max_edges,
    const double device[6],quantapdf_composer_path_command *scratch,
    quantapdf_composer_path_operation *out_fill);

#ifdef __cplusplus
}
#endif
#endif

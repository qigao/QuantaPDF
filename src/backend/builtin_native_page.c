#include "backend/builtin_native_page.h"
#include "backend/builtin_page_view.h"
#include "backend/native_prepared_page_v1.h"
#include <float.h>
#include <stdlib.h>
#include <string.h>

const quantapdf_native_page_limits quantapdf_native_default_limits = {
    {SIZE_MAX,SIZE_MAX,SIZE_MAX,1000000u,1000000u,4000000u,8u},
    {QUANTAPDF_NATIVE_DEVICE_MAX_PIXELS,SIZE_MAX,QUANTAPDF_NATIVE_RASTER_MAX_EDGES,
     QUANTAPDF_NATIVE_DEVICE_MAX_PIXELS*QUANTAPDF_NATIVE_SCENE_WORK_PER_PIXEL,
     1000000u,4000000u}
};

quantapdf_status quantapdf_native_hit_test(
    void *builtin_edit,int page_index,quantapdf_point point,float dpi,
    quantapdf_context_lease_internal *lease,int nested,quantapdf_page_object_path *out_path)
{
    quantapdf_ir ir={0};
    quantapdf_qpdf_paint_index *index=NULL;
    quantapdf_status status=quantapdf_qpdf_edit_page_to_ir(builtin_edit,page_index,
        &quantapdf_native_default_limits.source,&ir,nested,&index);
    if(status!=QUANTAPDF_OK)return status;
    if(point.x<0 || point.y<0 || point.x>=ir.source_canvas.width_points ||
       point.y>=ir.source_canvas.height_points)goto cleanup;
    const double x=floor(point.x*dpi/72.0),y=floor(point.y*dpi/72.0);
    const double unit=72.0/dpi;
    if((x+0.75)*unit>FLT_MAX || (y+0.75)*unit>FLT_MAX) {
        status=QUANTAPDF_ERROR_UNSUPPORTED;
        goto cleanup;
    }
    /* Interior endpoints select exactly one enclosing pixel, even after
     * region coordinates are converted to float by the device planner. */
    const quantapdf_native_page_device device={
        .dpi=dpi,.clip_enabled=1,.alpha=1,
        .clip={(x+0.25)*unit,(y+0.25)*unit,(x+0.75)*unit,(y+0.75)*unit}};
    quantapdf_native_source_page_v1 prepared={0};
    quantapdf_ir_raster_image sample={0};
    size_t draw=SIZE_MAX;
    status=quantapdf_native_source_page_prepare_context_v1(
        &ir,&quantapdf_native_default_limits.raster,&device,lease,&prepared);
    if(status==QUANTAPDF_OK) {
        prepared.compiled.exact.hit_draw=&draw;
        status=quantapdf_native_source_page_execute_v1(&prepared,NULL,&sample);
    }
    if(status==QUANTAPDF_OK && draw!=SIZE_MAX) {
        /* Scene lowers a text paint into one draw per glyph. Every other
         * operation has one draw. Empty glyph runs consume no slots. */
        status=QUANTAPDF_ERROR_BACKEND;
        for(size_t i=0u;i<prepared.ir.operation_count;++i) {
            const quantapdf_composer_operation *op=&prepared.ir.operations[i];
            size_t count=op->kind==QUANTAPDF_COMPOSER_OPERATION_TEXT_OUTLINES?
                op->value.text_outlines.glyph_count:1u;
            if(draw<count) {
                quantapdf_qpdf_paint_path(index,i,out_path);
                status=QUANTAPDF_OK;
                break;
            }
            draw-=count;
        }
    }
    quantapdf_ir_raster_image_dispose(&sample);
    quantapdf_native_source_page_dispose_v1(&prepared);
cleanup:
    quantapdf_ir_dispose(&ir);
    quantapdf_qpdf_drop_paint_index(index);
    return status;
}

static quantapdf_status render_ir(quantapdf_ir *ir,
    const quantapdf_native_page_limits *limits,const quantapdf_native_page_device *device,
    quantapdf_context_lease_internal *lease,quantapdf_ir_raster_image *out)
{
    quantapdf_native_source_page_v1 prepared={0};
    quantapdf_status status=quantapdf_native_source_page_prepare_context_v1(
        ir,&limits->raster,device,lease,&prepared);
    if(status==QUANTAPDF_OK)
        status=quantapdf_native_source_page_execute_v1(&prepared,NULL,out);
    quantapdf_native_source_page_dispose_v1(&prepared);
    quantapdf_ir_dispose(ir);
    return status;
}

quantapdf_status quantapdf_native_render_edit_page(
    void *builtin_edit,int page_index,float dpi,quantapdf_context_lease_internal *lease,
    double *width,double *height,quantapdf_ir_raster_image *out)
{
    quantapdf_ir ir={0};
    const quantapdf_native_page_device device={.page_index=(size_t)page_index,.dpi=dpi};
    quantapdf_status status=quantapdf_qpdf_edit_page_to_ir(builtin_edit,page_index,
        &quantapdf_native_default_limits.source,&ir,0,NULL);
    if(status!=QUANTAPDF_OK)return status;
    *width=ir.source_canvas.width_points;
    *height=ir.source_canvas.height_points;
    return render_ir(&ir,&quantapdf_native_default_limits,&device,lease,out);
}

quantapdf_status quantapdf_builtin_render_page(
    void *builtin_page,
    const quantapdf_native_page_limits *limits,
    const quantapdf_native_page_device *device,
    quantapdf_context_lease_internal *lease,
    quantapdf_ir_raster_image *out)
{
    quantapdf_ir ir={0};
    memset(out,0,sizeof(*out));
    const quantapdf_builtin_page_view page=quantapdf_builtin_page_borrow(builtin_page);
    quantapdf_status status=quantapdf_qpdf_page_to_ir(page.document,page.page_index,&limits->source,&ir);
    if(status!=QUANTAPDF_OK)return status;
    return render_ir(&ir,limits,device,lease,out);
}

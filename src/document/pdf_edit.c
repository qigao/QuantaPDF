#include "document/document_internal.h"
#include "core/output_internal.h"
#include "backend/builtin_native_page.h"
#include "render/native_backend_rgb_v1.h"
#include "pdf_edit_internal.h"
#include "composer/composer_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

quantapdf_status quantapdf_pdf_edit_begin(
    quantapdf_document *source,
    quantapdf_pdf_edit **out_edit)
{
    quantapdf_pdf_edit *edit;
    quantapdf_status status;

    if (out_edit == NULL)
        return QUANTAPDF_ERROR_ARGUMENT;
    *out_edit = NULL;
    if (source == NULL || source->backend == NULL)
        return QUANTAPDF_ERROR_ARGUMENT;
    status = quantapdf_context_retain_internal(source->context);
    if (status != QUANTAPDF_OK)
        return status;
    edit = (quantapdf_pdf_edit *)quantapdf_context_allocate_internal(
        source->context, sizeof(*edit));
    if (edit == NULL) {
        quantapdf_drop_context(source->context);
        return QUANTAPDF_ERROR_NOMEM;
    }
    edit->context = source->context;
    edit->ops = source->ops->edit_ops;
    status = source->ops->edit_begin(source->backend, &edit->backend);
    if (status != QUANTAPDF_OK) {
        free(edit);
        quantapdf_drop_context(source->context);
        return status;
    }
    *out_edit = edit;
    return QUANTAPDF_OK;
}

quantapdf_status quantapdf_pdf_edit_page_objects(
    quantapdf_pdf_edit *edit, int page_index, quantapdf_page_object_kind *kinds,
    size_t capacity, size_t *out_count)
{
    const quantapdf_page_object_path root = {0};
    return quantapdf_pdf_edit_path_objects(edit, page_index, &root, kinds, capacity, out_count);
}

quantapdf_status quantapdf_pdf_edit_path_objects(
    quantapdf_pdf_edit *edit, int page_index, const quantapdf_page_object_path *parent,
    quantapdf_page_object_kind *kinds, size_t capacity, size_t *out_count)
{
    if (out_count == NULL)
        return QUANTAPDF_ERROR_ARGUMENT;
    *out_count = 0;
    if (edit == NULL || page_index < 0 || (capacity && !kinds) ||
        !parent || parent->depth >= QUANTAPDF_PAGE_OBJECT_PATH_CAPACITY)
        return QUANTAPDF_ERROR_ARGUMENT;
    const quantapdf_backend_content_request request = {
        .parents = parent->indices, .parent_count = parent->depth,
        .action = QUANTAPDF_CONTENT_LIST, .kinds = kinds, .capacity = capacity, .count = out_count};
    return edit->ops->content(edit->backend, page_index, &request);
}

static quantapdf_status edit_hit(
    quantapdf_pdf_edit *edit, int page_index, quantapdf_point point,
    float dpi, int nested, quantapdf_page_object_path *out_path)
{
    if (!out_path)
        return QUANTAPDF_ERROR_ARGUMENT;
    *out_path = (quantapdf_page_object_path){0};
    if (!edit || page_index < 0 || !isfinite(point.x) || !isfinite(point.y) ||
        !isfinite(dpi) || dpi <= 0)
        return QUANTAPDF_ERROR_ARGUMENT;
    quantapdf_context_lease_internal lease = {0};
    quantapdf_status status = quantapdf_context_lease_acquire_internal(edit->context, &lease);
    if (status != QUANTAPDF_OK)
        return status;
    status = quantapdf_native_hit_test(edit->backend, page_index, point, dpi, &lease, nested, out_path);
    quantapdf_context_lease_drop_internal(&lease);
    return status;
}

quantapdf_status quantapdf_pdf_edit_hit_test(
    quantapdf_pdf_edit *edit, int page_index, quantapdf_point point,
    float dpi, size_t *out_index)
{
    if (!out_index)
        return QUANTAPDF_ERROR_ARGUMENT;
    quantapdf_page_object_path path;
    quantapdf_status status = edit_hit(edit, page_index, point, dpi, 0, &path);
    *out_index = path.depth ? path.indices[0] : SIZE_MAX;
    return status;
}

quantapdf_status quantapdf_pdf_edit_hit_test_path(
    quantapdf_pdf_edit *edit, int page_index, quantapdf_point point,
    float dpi, quantapdf_page_object_path *out_path)
{
    return edit_hit(edit, page_index, point, dpi, 1, out_path);
}

static quantapdf_status edit_path(
    quantapdf_pdf_edit *edit, int page_index, const quantapdf_page_object_path *path,
    enum quantapdf_content_action action, quantapdf_point point, const quantapdf_ir *replacement)
{
    if (!edit || page_index < 0 || !path || !path->depth ||
        path->depth > QUANTAPDF_PAGE_OBJECT_PATH_CAPACITY ||
        !isfinite(point.x) || !isfinite(point.y))
        return QUANTAPDF_ERROR_ARGUMENT;
    if (action == QUANTAPDF_CONTENT_REPLACE) {
        if (!replacement || replacement->page_count != 1u || !replacement->operation_count)
            return QUANTAPDF_ERROR_ARGUMENT;
        /* The replacement introduces one more Form invocation. */
        if (replacement->link_count || replacement->outline_count ||
            path->depth == QUANTAPDF_PAGE_OBJECT_PATH_CAPACITY)
            return QUANTAPDF_ERROR_UNSUPPORTED;
    }
    const quantapdf_backend_content_request request = {
        .action = action, .index = path->indices[path->depth - 1u],
        .parents = path->indices, .parent_count = path->depth - 1u,
        .point = point, .replacement = replacement};
    return edit->ops->content(edit->backend, page_index, &request);
}

quantapdf_status quantapdf_pdf_edit_object_move(
    quantapdf_pdf_edit *edit, int page_index, size_t index, quantapdf_point delta)
{
    const quantapdf_page_object_path path = {1, {index}};
    return quantapdf_pdf_edit_path_move(edit, page_index, &path, delta);
}

quantapdf_status quantapdf_pdf_edit_object_delete(
    quantapdf_pdf_edit *edit, int page_index, size_t index)
{
    const quantapdf_page_object_path path = {1, {index}};
    return quantapdf_pdf_edit_path_delete(edit, page_index, &path);
}

quantapdf_status quantapdf_pdf_edit_object_replace(
    quantapdf_pdf_edit *edit, int page_index, size_t index, quantapdf_point origin,
    const quantapdf_composer *replacement)
{
    const quantapdf_page_object_path path = {1, {index}};
    return quantapdf_pdf_edit_path_replace(edit, page_index, &path, origin, replacement);
}

quantapdf_status quantapdf_pdf_edit_path_move(
    quantapdf_pdf_edit *edit, int page_index, const quantapdf_page_object_path *path,
    quantapdf_point delta)
{
    return edit_path(edit, page_index, path, QUANTAPDF_CONTENT_MOVE, delta, NULL);
}

quantapdf_status quantapdf_pdf_edit_path_delete(
    quantapdf_pdf_edit *edit, int page_index, const quantapdf_page_object_path *path)
{
    return edit_path(edit, page_index, path, QUANTAPDF_CONTENT_DELETE, (quantapdf_point){0}, NULL);
}

quantapdf_status quantapdf_pdf_edit_path_replace(
    quantapdf_pdf_edit *edit, int page_index, const quantapdf_page_object_path *path,
    quantapdf_point origin, const quantapdf_composer *replacement)
{
    return edit_path(edit, page_index, path, QUANTAPDF_CONTENT_REPLACE, origin,
                     replacement ? &replacement->ir : NULL);
}

quantapdf_status quantapdf_pdf_edit_reflow_text(
    quantapdf_pdf_edit *edit, int page_index,
    const quantapdf_pdf_text_frame *frames, size_t frame_count,
    const char *text_utf8, const quantapdf_composer *fonts,
    const quantapdf_composer_embedded_text_options *options)
{
    const quantapdf_pdf_flow_page page = {page_index, frames, frame_count};
    return quantapdf_pdf_edit_reflow_pages(edit, &page, 1, text_utf8, fonts, options);
}

quantapdf_status quantapdf_pdf_edit_reflow_pages(
    quantapdf_pdf_edit *edit, const quantapdf_pdf_flow_page *pages, size_t page_count,
    const char *text_utf8, const quantapdf_composer *fonts,
    const quantapdf_composer_embedded_text_options *options)
{
    if (!edit || !pages || !page_count || !text_utf8 ||
        !quantapdf_embedded_style_valid_internal(fonts, options) || !options->wrap)
        return QUANTAPDF_ERROR_ARGUMENT;
    if (options->struct_size >= QUANTAPDF_COMPOSER_EMBEDDED_TEXT_OPTIONS_V2_MIN_SIZE &&
        options->graphics_state_id != 0u)
        return QUANTAPDF_ERROR_UNSUPPORTED;
    const quantapdf_backend_paragraph paragraph = {
        .pages=pages, .page_count=page_count, .text=text_utf8,
        .font=&fonts->ir.resources.fonts[options->font_id - 1u], .options=options};
    const quantapdf_backend_content_request request = {
        .action = QUANTAPDF_CONTENT_REFLOW, .paragraph = &paragraph};
    return edit->ops->content(edit->backend, pages[0].page_index, &request);
}

quantapdf_status quantapdf_pdf_edit_detect_paragraphs(
    quantapdf_pdf_edit *edit, int page_index,
    quantapdf_pdf_paragraph_frame **out_frames, size_t *out_count, char **out_utf8)
{
    if (out_frames) *out_frames = NULL;
    if (out_count) *out_count = 0;
    if (out_utf8) *out_utf8 = NULL;
    if (!edit || page_index < 0 || !out_frames || !out_count || !out_utf8)
        return QUANTAPDF_ERROR_ARGUMENT;
    return edit->ops->detect_paragraphs(
        edit->backend, page_index, out_frames, out_count, out_utf8);
}

/* Cover both the renderer's DPI grid and the final image stretched to the
 * page edges. Fractional page dimensions can make these grids differ by a
 * sample. Include a guard pixel outside each edge for rounding. */
static size_t mask_edge(double point,double extent,size_t pixels,float dpi,int upper)
{
    const double device=point*dpi/72.0;
    const double image=point/extent*(double)pixels;
    double edge=upper?ceil(fmax(device,image))+1.0:floor(fmin(device,image))-1.0;
    if(edge<=0.0)return 0;
    if(edge>=(double)pixels)return pixels;
    return (size_t)edge;
}

static quantapdf_status redact_page(
    quantapdf_context *context,void *backend,int page_index,const quantapdf_pdf_redaction *regions,
    size_t region_count,float dpi,quantapdf_composer *composer)
{
    quantapdf_context_lease_internal lease={0};
    quantapdf_ir_raster_image image={0};
    quantapdf_backend_bitmap rgb={0};
    double width=0,height=0;
    quantapdf_status status=quantapdf_context_lease_acquire_internal(context,&lease);
    if(status!=QUANTAPDF_OK)return status;
    status=quantapdf_native_render_edit_page(backend,page_index,dpi,&lease,&width,&height,&image);
    quantapdf_context_lease_drop_internal(&lease);
    if(status!=QUANTAPDF_OK)goto cleanup;
    if(!(width>0 && height>0)) {
        status=QUANTAPDF_ERROR_UNSUPPORTED;
        goto cleanup;
    }
    for(size_t i=0;i<region_count;++i) {
        if(regions[i].page_index!=page_index)continue;
        const quantapdf_rect r=regions[i].bounds;
        if(!(r.x0>=0 && r.y0>=0 && r.x0<r.x1 && r.y0<r.y1 && r.x1<=width && r.y1<=height)) {
            status=QUANTAPDF_ERROR_ARGUMENT;
            goto cleanup;
        }
        const size_t x0=mask_edge(r.x0,width,image.width,dpi,0);
        const size_t x1=mask_edge(r.x1,width,image.width,dpi,1);
        const size_t y0=mask_edge(r.y0,height,image.height,dpi,0);
        const size_t y1=mask_edge(r.y1,height,image.height,dpi,1);
        for(size_t y=y0;y<y1;++y) {
            unsigned char *row=image.pixels+y*image.stride;
            for(size_t x=x0;x<x1;++x) {
                memset(row+4u*x,0,3);
                row[4u*x+3u]=255;
            }
        }
    }
    status=quantapdf_native_rgba_to_backend_rgb_v1(
        &image,quantapdf_native_default_limits.raster.max_pixels,&rgb);
    if(status!=QUANTAPDF_OK)goto cleanup;
    const quantapdf_composer_page_options page={sizeof(page),(float)width,(float)height,0xffffffffu};
    const quantapdf_composer_raster raster={sizeof(raster),QUANTAPDF_COMPOSER_RASTER_RGB24,
        (uint32_t)rgb.width,(uint32_t)rgb.height,(size_t)rgb.stride,rgb.data,rgb.size};
    const quantapdf_rect bounds={0,0,page.width_points,page.height_points};
    const quantapdf_composer_image_options fit={QUANTAPDF_COMPOSER_IMAGE_FIT_STRETCH,0};
    size_t index=0;
    quantapdf_composer_image_id id=0;
    status=quantapdf_composer_add_page(composer,&page,&index);
    if(status!=QUANTAPDF_OK)goto cleanup;
    /* The opaque full-page raster already contains the paper color. */
    composer->ir.pages[index].suppress_background=1;
    status=quantapdf_composer_add_raster(composer,&raster,&id);
    if(status==QUANTAPDF_OK)status=quantapdf_composer_draw_image(composer,index,id,&bounds,&fit);
cleanup:
    free(rgb.data);
    quantapdf_ir_raster_image_dispose(&image);
    return status;
}

static quantapdf_status redaction_pages(quantapdf_pdf_edit *edit,
    const quantapdf_pdf_redaction *regions,size_t region_count,int *count)
{
    if(!edit || !regions || !region_count)
        return QUANTAPDF_ERROR_ARGUMENT;
    const size_t max_regions=1024u;
    if(region_count>max_regions)return QUANTAPDF_ERROR_UNSUPPORTED;
    quantapdf_status status=edit->ops->page_count(edit->backend,count);
    if(status!=QUANTAPDF_OK)return status;
    for(size_t i=0;i<region_count;++i)
        if(regions[i].page_index<0 || regions[i].page_index>=*count)
            return QUANTAPDF_ERROR_ARGUMENT;
    return QUANTAPDF_OK;
}

quantapdf_status quantapdf_pdf_edit_export_redacted(
    quantapdf_pdf_edit *edit,const quantapdf_pdf_redaction *regions,
    size_t region_count,quantapdf_output **out_output)
{
    if(!out_output)return QUANTAPDF_ERROR_ARGUMENT;
    *out_output=NULL;
    int count=0;
    quantapdf_status status=redaction_pages(edit,regions,region_count,&count);
    if(status!=QUANTAPDF_OK)return status;
    quantapdf_output *output=NULL;
    status=quantapdf_output_create_internal(edit->context,&output);
    if(status!=QUANTAPDF_OK)return status;
    void *copy=NULL;
    status=edit->ops->prepare_redaction(edit->backend,&copy);
    if(status==QUANTAPDF_OK)
        status=edit->ops->redact(copy?copy:edit->backend,count,regions,region_count,
            &quantapdf_native_default_limits.source,&output->data,&output->size);
    if(copy)edit->ops->drop(copy);
    if(status!=QUANTAPDF_OK) {
        quantapdf_drop_output(output);
        return status;
    }
    *out_output=output;
    return QUANTAPDF_OK;
}

quantapdf_status quantapdf_pdf_edit_export_redacted_raster(
    quantapdf_pdf_edit *edit,const quantapdf_pdf_redaction *regions,
    size_t region_count,float dpi,quantapdf_output **out_output)
{
    if(!out_output)return QUANTAPDF_ERROR_ARGUMENT;
    *out_output=NULL;
    if(!isfinite(dpi) || dpi<=0)return QUANTAPDF_ERROR_ARGUMENT;
    int count=0;
    quantapdf_status status=redaction_pages(edit,regions,region_count,&count);
    if(status!=QUANTAPDF_OK)return status;
    /* The destination receives only page dimensions and opaque RGB bytes.
     * No source PDF object, attachment, metadata or text is copied. */
    quantapdf_composer *composer=NULL;
    status=quantapdf_composer_create_with_context(edit->context,NULL,&composer);
    if(status!=QUANTAPDF_OK)return status;
    void *copy=NULL;
    status=edit->ops->prepare_redaction(edit->backend,&copy);
    for(int i=0;i<count && status==QUANTAPDF_OK;++i)
        status=redact_page(edit->context,copy?copy:edit->backend,i,regions,region_count,dpi,composer);
    if(copy)edit->ops->drop(copy);
    if(status==QUANTAPDF_OK)status=quantapdf_composer_finish(composer,out_output);
    quantapdf_drop_composer(composer);
    return status;
}

quantapdf_status quantapdf_pdf_edit_snapshot(
    quantapdf_pdf_edit *edit,
    quantapdf_output **out_output)
{
    quantapdf_output *output;
    quantapdf_status status;

    if (out_output == NULL)
        return QUANTAPDF_ERROR_ARGUMENT;
    *out_output = NULL;
    if (edit == NULL || edit->backend == NULL)
        return QUANTAPDF_ERROR_ARGUMENT;
    status = quantapdf_output_create_internal(edit->context, &output);
    if (status != QUANTAPDF_OK)
        return status;
    status = edit->ops->snapshot(
        edit->backend,
#if defined(QUANTAPDF_TESTING)
        &edit->test_fault,
#else
        NULL,
#endif
        &output->data, &output->size);
    if (status != QUANTAPDF_OK) {
        quantapdf_drop_output(output);
        return status;
    }
    *out_output = output;
    return QUANTAPDF_OK;
}

void quantapdf_drop_pdf_edit(quantapdf_pdf_edit *edit)
{
    quantapdf_context *context;
    if (edit == NULL)
        return;
    context = edit->context;
    edit->ops->drop(edit->backend);
    free(edit);
    quantapdf_drop_context(context);
}

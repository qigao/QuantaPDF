#include "core/bitmap_internal.h"
#include "document/document_internal.h"
#include "backend/builtin_native_bitmap.h"
#include "render/ir_raster_v1.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Quarter turns permute entire pixels after sampling at the requested DPI.
 * Both packed layouts have the same pixel count and byte size after a turn. */
static quantapdf_status quantapdf_native_rotate_bitmap(
    quantapdf_backend_bitmap *bitmap, int rotation)
{
    const size_t sw=(size_t)bitmap->width, sh=(size_t)bitmap->height;
    const size_t channels=(size_t)bitmap->components;
    const size_t width=rotation==180?sw:sh;
    const size_t height=rotation==180?sh:sw;
    const size_t stride=width*channels;
    unsigned char *turned=(unsigned char *)malloc(bitmap->size);
    if(turned==NULL)return QUANTAPDF_ERROR_NOMEM;

    for(size_t y=0u;y<sh;++y)
        for(size_t x=0u;x<sw;++x) {
            const size_t dx=rotation==90?sh-1u-y:rotation==180?sw-1u-x:y;
            const size_t dy=rotation==90?x:rotation==180?sh-1u-y:sw-1u-x;
            memcpy(turned+dy*stride+dx*channels,
                   bitmap->data+y*(size_t)bitmap->stride+x*channels,channels);
        }
    free(bitmap->data);
    bitmap->data=turned;
    bitmap->width=(int)width;
    bitmap->height=(int)height;
    bitmap->stride=(int)stride;
    return QUANTAPDF_OK;
}

static quantapdf_status quantapdf_render_page_transformed(
    quantapdf_page *page,
    float dpi,
    float rotation_degrees,
    const quantapdf_rect *clip,
    int alpha,
    quantapdf_bitmap **out_bitmap)
{
    quantapdf_bitmap *bitmap;
    quantapdf_backend_bitmap rendered = {0};
    quantapdf_context_lease_internal prepared_domain={0};
    quantapdf_status status;
    quantapdf_native_page_device device = {0};

    if (out_bitmap == NULL)
        return QUANTAPDF_ERROR_ARGUMENT;
    *out_bitmap = NULL;

    if (page == NULL || page->document == NULL || page->backend == NULL ||
        page->context == NULL || page->document->context != page->context ||
        !isfinite(dpi) || dpi <= 0.0f ||
        !isfinite(rotation_degrees) || (alpha != 0 && alpha != 1))
        return QUANTAPDF_ERROR_ARGUMENT;

    /* Source resolves the page's intrinsic orientation first. The caller's
     * quarter turn permutes the selected region after native sampling. */
    if (page->page_index < 0 ||
        (rotation_degrees != 0.0f &&
         rotation_degrees != 90.0f &&
         rotation_degrees != 180.0f &&
         rotation_degrees != 270.0f))
        return QUANTAPDF_ERROR_UNSUPPORTED;
    device.page_index = (size_t)page->page_index;
    device.dpi = dpi;
    device.clip_enabled = clip != NULL;
    if(clip!=NULL)device.clip=*clip;
    device.alpha = alpha;

    status = quantapdf_context_retain_internal(page->context);
    if (status != QUANTAPDF_OK)
        return status;
    bitmap = (quantapdf_bitmap *)quantapdf_context_allocate_internal(
        page->context, sizeof(*bitmap));
    if (bitmap == NULL) {
        quantapdf_drop_context(page->context);
        return QUANTAPDF_ERROR_NOMEM;
    }
    bitmap->context = page->context;
    status=quantapdf_context_lease_acquire_internal(page->context,&prepared_domain);
    if(status!=QUANTAPDF_OK) {
        free(bitmap);quantapdf_drop_context(page->context);return status;
    }


    status=quantapdf_builtin_render_bitmap(
        page->backend,&quantapdf_native_default_limits,&device,&prepared_domain,&rendered);
    if(status==QUANTAPDF_OK && rotation_degrees!=0.0f)
        status=quantapdf_native_rotate_bitmap(&rendered,(int)rotation_degrees);
    quantapdf_context_lease_drop_internal(&prepared_domain);
    if (status != QUANTAPDF_OK) {
        free(rendered.data);
        free(bitmap);
        quantapdf_drop_context(page->context);
        return status;
    }

    bitmap->data = rendered.data;
    bitmap->size = rendered.size;
    bitmap->width = rendered.width;
    bitmap->height = rendered.height;
    bitmap->stride = rendered.stride;
    bitmap->components = rendered.components;

    *out_bitmap = bitmap;
    return QUANTAPDF_OK;
}

quantapdf_status quantapdf_render_page(
    quantapdf_page *page,
    quantapdf_bitmap **out_bitmap)
{
    return quantapdf_render_page_transformed(
        page,
        72.0f,
        0.0f,
        NULL,
        0,
        out_bitmap);
}

quantapdf_status quantapdf_render_page_with_options(
    quantapdf_page *page,
    const quantapdf_render_options *options,
    quantapdf_bitmap **out_bitmap)
{
    if(out_bitmap==NULL)return QUANTAPDF_ERROR_ARGUMENT;
    *out_bitmap=NULL;
    if(page==NULL || options==NULL)return QUANTAPDF_ERROR_ARGUMENT;
    if(options->clip_enabled &&
       (!isfinite(options->clip.x0) || !isfinite(options->clip.y0) ||
        !isfinite(options->clip.x1) || !isfinite(options->clip.y1) ||
        options->clip.x1<=options->clip.x0 || options->clip.y1<=options->clip.y0))
        return QUANTAPDF_ERROR_ARGUMENT;
    return quantapdf_render_page_transformed(page,options->dpi,
        options->rotation_degrees,options->clip_enabled?&options->clip:NULL,
        options->alpha,out_bitmap);
}

/* Deterministic RGB area resampling for an ALREADY fully admitted native
 * page. Bound work by the same surface limit as the native device.
 * Integer numerator intersections avoid floating accumulation, precision
 * drift and a second imaging provider. The Bitmap keeps its single Context
 * reference; on failure the caller drops the original complete bitmap. */
static quantapdf_status quantapdf_native_thumbnail_reduce(
    quantapdf_bitmap *bitmap, size_t max_width, size_t max_height)
{
    size_t sw, sh, source_stride, tw, th, target_stride, target_size;
    uint64_t denominator;
    unsigned char *dst;

    if(bitmap==NULL || bitmap->data==NULL ||
       bitmap->width<=0 || bitmap->height<=0 ||
       bitmap->stride<=0 || bitmap->components!=3 ||
       max_width==0u || max_height==0u)
        return QUANTAPDF_ERROR_BACKEND;
    sw=(size_t)bitmap->width;
    sh=(size_t)bitmap->height;
    if(sw>SIZE_MAX/3u || sh>SIZE_MAX/sw ||
       sw*sh>QUANTAPDF_NATIVE_DEVICE_MAX_PIXELS || bitmap->stride!=(int)(sw*3u))
        return QUANTAPDF_ERROR_BACKEND;
    source_stride=sw*3u;
    if(sh>SIZE_MAX/source_stride ||
       bitmap->size!=sh*source_stride)
        return QUANTAPDF_ERROR_BACKEND;

    /* Existing fit-without-upscaling behavior, but the input image is
     * ALWAYS Native Source V10; we do not ask any backend to rescale. */
    if(sw<=max_width && sh<=max_height)
        return QUANTAPDF_OK;
    if((uint64_t)max_width*(uint64_t)sh <=
       (uint64_t)max_height*(uint64_t)sw) {
        tw=max_width;
        th=(size_t)((uint64_t)sh*(uint64_t)tw/(uint64_t)sw);
    } else {
        th=max_height;
        tw=(size_t)((uint64_t)sw*(uint64_t)th/(uint64_t)sh);
    }
    if(tw==0u)tw=1u;
    if(th==0u)th=1u;
    if(tw>max_width || th>max_height ||
       tw>sw || th>sh || tw>SIZE_MAX/3u ||
       th>SIZE_MAX/(tw*3u))
        return QUANTAPDF_ERROR_BACKEND;
    target_stride=tw*3u;
    target_size=target_stride*th;
    dst=(unsigned char *)malloc(target_size);
    if(dst==NULL)return QUANTAPDF_ERROR_NOMEM;
    denominator=(uint64_t)sw*(uint64_t)sh;

    for(size_t y=0u;y<th;++y) {
        const uint64_t y0=(uint64_t)y*(uint64_t)sh;
        const uint64_t y1=(uint64_t)(y+1u)*(uint64_t)sh;
        const size_t sy_start=(size_t)(y0/(uint64_t)th);
        const size_t sy_end=(size_t)((y1+(uint64_t)th-1u)/(uint64_t)th);
        for(size_t x=0u;x<tw;++x) {
            const uint64_t x0=(uint64_t)x*(uint64_t)sw;
            const uint64_t x1=(uint64_t)(x+1u)*(uint64_t)sw;
            const size_t sx_start=(size_t)(x0/(uint64_t)tw);
            const size_t sx_end=(size_t)((x1+(uint64_t)tw-1u)/(uint64_t)tw);
            uint64_t sums[3]={0u,0u,0u};
            for(size_t sy=sy_start;sy<sy_end;++sy) {
                const uint64_t ay=(uint64_t)sy*(uint64_t)th;
                const uint64_t by=(uint64_t)(sy+1u)*(uint64_t)th;
                const uint64_t low=y0>ay?y0:ay;
                const uint64_t high=y1<by?y1:by;
                const uint64_t wy=high-low;
                for(size_t sx=sx_start;sx<sx_end;++sx) {
                    const uint64_t ax=(uint64_t)sx*(uint64_t)tw;
                    const uint64_t bx=(uint64_t)(sx+1u)*(uint64_t)tw;
                    const uint64_t left=x0>ax?x0:ax;
                    const uint64_t right=x1<bx?x1:bx;
                    const uint64_t weight=(right-left)*wy;
                    const unsigned char *const pixel=
                        bitmap->data+sy*source_stride+sx*3u;
                    for(size_t channel=0u;channel<3u;++channel)
                        sums[channel]+=weight*(uint64_t)pixel[channel];
                }
            }
            for(size_t channel=0u;channel<3u;++channel)
                dst[y*target_stride+x*3u+channel]=
                    (unsigned char)((sums[channel]+denominator/2u)/
                                    denominator);
        }
    }
    free(bitmap->data);
    bitmap->data=dst;
    bitmap->size=target_size;
    bitmap->width=(int)tw;
    bitmap->height=(int)th;
    bitmap->stride=(int)target_stride;
    return QUANTAPDF_OK;
}

quantapdf_status quantapdf_render_thumbnail(
    quantapdf_page *page,
    int max_width,
    int max_height,
    quantapdf_bitmap **out_bitmap)
{
    quantapdf_bitmap *complete=NULL;
    quantapdf_status status;
    if(out_bitmap==NULL)return QUANTAPDF_ERROR_ARGUMENT;
    *out_bitmap=NULL;
    if(page==NULL || max_width<=0 || max_height<=0)
        return QUANTAPDF_ERROR_ARGUMENT;

    /* Only the full native page is allowed to paint source content.
     * Missing glyph/form/color/clip features still refuse atomically,
     * rather than silently omitting them from a smaller output. */
    status=quantapdf_render_page(page,&complete);
    if(status!=QUANTAPDF_OK)return status;
    status=quantapdf_native_thumbnail_reduce(
        complete,(size_t)max_width,(size_t)max_height);
    if(status!=QUANTAPDF_OK){
        quantapdf_drop_bitmap(complete);
        return status;
    }
    *out_bitmap=complete;
    return QUANTAPDF_OK;
}

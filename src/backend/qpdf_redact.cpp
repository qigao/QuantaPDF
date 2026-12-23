#include "qpdf_redact.h"
#include "qpdf_composer.h"
#include "qpdf_edit.h"
#include "render/ir_stroke_polyline_v1.h"

#include <qpdf/QPDF.hh>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>

namespace quantapdf::detail {
namespace {
using rect=quantapdf_rect;
using operation=quantapdf_composer_operation;
using command=quantapdf_composer_path_command;
using transform=quantapdf_affine_transform;

struct rejected {quantapdf_status status;};
void require(bool ok,quantapdf_status status=QUANTAPDF_ERROR_UNSUPPORTED)
{
    if(!ok)throw rejected{status};
}
void check(quantapdf_status status) {require(status==QUANTAPDF_OK,status);}

bool contains(rect outer,rect inner)
{
    return outer.x0<=inner.x0 && outer.y0<=inner.y0 &&
           outer.x1>=inner.x1 && outer.y1>=inner.y1;
}
rect intersection(rect a,rect b)
{
    return {std::max(a.x0,b.x0),std::max(a.y0,b.y0),
            std::min(a.x1,b.x1),std::min(a.y1,b.y1)};
}
bool identity(transform t)
{
    return !t.b && !t.c && !t.e && !t.f && ((!t.a && !t.d) || (t.a==1 && t.d==1));
}

// Accept one rectangle, with either an implicit or explicit closing edge.
// Four distinct corners and alternating axes exclude retraced subpaths.
bool rectangle(std::span<const command> path,rect& box)
{
    if(!path.empty() && path.back().kind==QUANTAPDF_COMPOSER_PATH_CLOSE)
        path=path.first(path.size()-1);
    if(path.size()==5 && path[4].kind==QUANTAPDF_COMPOSER_PATH_LINE_TO &&
       path[4].point1.x==path[0].point1.x && path[4].point1.y==path[0].point1.y)
        path=path.first(4);
    if(path.size()!=4 || path[0].kind!=QUANTAPDF_COMPOSER_PATH_MOVE_TO)return false;
    bool horizontal=path[0].point1.y==path[1].point1.y;
    for(size_t i=0;i<4;++i) {
        if(i && path[i].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO)return false;
        const auto a=path[i].point1,b=path[(i+1)%4].point1;
        if((a.y==b.y)!=horizontal || (a.x==b.x)==horizontal)return false;
        horizontal=!horizontal;
    }
    const auto a=path[0].point1,c=path[2].point1;
    box={std::min(a.x,c.x),std::min(a.y,c.y),std::max(a.x,c.x),std::max(a.y,c.y)};
    return true;
}

// The control polygon encloses every cubic. Include transformed square caps
// and miter tips before deciding that an entire painted path is disjoint.
rect path_extent(const quantapdf_composer_path_operation& path)
{
    const auto& options=path.options;
    auto t=options.transform;
    if(identity(t))t={1,0,0,1,0,0};
    rect box{INFINITY,INFINITY,-INFINITY,-INFINITY};
    auto add=[&](quantapdf_point p) {
        double x=t.a*p.x+t.c*p.y+t.e,y=t.b*p.x+t.d*p.y+t.f;
        require(std::isfinite(x) && std::isfinite(y));
        box.x0=std::min(box.x0,x);box.y0=std::min(box.y0,y);
        box.x1=std::max(box.x1,x);box.y1=std::max(box.y1,y);
    };
    for(auto& c:std::span(path.commands,path.command_count)) {
        if(c.kind==QUANTAPDF_COMPOSER_PATH_CLOSE)continue;
        add(c.point1);
        if(c.kind==QUANTAPDF_COMPOSER_PATH_CUBIC_TO) {add(c.point2);add(c.point3);}
    }
    require(box.x0<=box.x1);
    if(options.stroke) {
        require(options.stroke_width>0);
        const double radius=0.5*options.stroke_width*std::max(2.f,options.miter_limit);
        const double x=radius*(std::abs(t.a)+std::abs(t.c));
        const double y=radius*(std::abs(t.b)+std::abs(t.d));
        box={box.x0-x,box.y0-y,box.x1+x,box.y1+y};
    }
    return box;
}

using point=quantapdf_point;
using contour_path=std::vector<command>;

void charge(size_t& remaining,size_t amount)
{
    require(amount<=remaining);
    remaining-=amount;
}

// Clip each closed subpath against one half-plane. Joining successive
// surviving arcs along the boundary preserves winding, including holes.
// The entire set of pieces is painted together with the original fill rule.
struct boundary {
    bool vertical,lower;
    double edge;
    size_t& work;
    contour_path result;
    point last{};
    bool started=false;

    double distance(point p) const
    {
        const auto v=vertical?p.x:p.y;
        return lower?v-edge:edge-v;
    }
    void connect(point p)
    {
        if(started && p.x==last.x && p.y==last.y)return;
        result.push_back({started?QUANTAPDF_COMPOSER_PATH_LINE_TO:
                                  QUANTAPDF_COMPOSER_PATH_MOVE_TO,p,{},{}});
        last=p;started=true;
    }
    void line(point a,point b)
    {
        const double u=distance(a),v=distance(b);
        if(u<0 && v<0)return;
        if((u<0)!=(v<0)) {
            const double t=u/(u-v);
            point cut{vertical?edge:std::lerp(a.x,b.x,t),
                      vertical?std::lerp(a.y,b.y,t):edge};
            if(u<0)a=cut;else b=cut;
        }
        if(a.x==b.x && a.y==b.y)return;
        connect(a);connect(b);
    }
    void cubic(point a,point b,point c,point d,unsigned depth)
    {
        charge(work,1);
        const auto [lo,hi]=std::minmax({distance(a),distance(b),distance(c),distance(d)});
        if(lo>=0) {
            connect(a);
            result.push_back({QUANTAPDF_COMPOSER_PATH_CUBIC_TO,b,c,d});
            last=d;
            return;
        }
        if(hi<=0)return;
        // De Casteljau subdivision keeps the original cubics away from
        // the cut. Only the crossing interval below PDF writer precision
        // becomes a chord. Never emit the unclipped source as a fallback.
        auto near=[&](point p) {
            return std::abs(p.x-a.x)<1e-5 && std::abs(p.y-a.y)<1e-5;
        };
        if(near(b) && near(c) && near(d)) {line(a,d);return;}
        require(depth<48);
        auto half=[](point p,point q){return point{(p.x+q.x)*.5,(p.y+q.y)*.5};};
        auto ab=half(a,b),bc=half(b,c),cd=half(c,d);
        auto abc=half(ab,bc),bcd=half(bc,cd),mid=half(abc,bcd);
        cubic(a,ab,abc,mid,depth+1);
        cubic(mid,bcd,cd,d,depth+1);
    }
    contour_path clip(std::span<const command> path)
    {
        charge(work,path.size());
        point first{},prev{};
        auto close=[&] {
            line(prev,first);
            if(started)result.push_back({QUANTAPDF_COMPOSER_PATH_CLOSE,{},{},{}});
            started=false;prev=first;
        };
        for(auto& c:path)switch(c.kind) {
        case QUANTAPDF_COMPOSER_PATH_MOVE_TO:
            close();first=prev=c.point1;break;
        case QUANTAPDF_COMPOSER_PATH_LINE_TO:
            line(prev,c.point1);prev=c.point1;break;
        case QUANTAPDF_COMPOSER_PATH_CUBIC_TO:
            cubic(prev,c.point1,c.point2,c.point3,0);prev=c.point3;break;
        case QUANTAPDF_COMPOSER_PATH_CLOSE:
            close();break;
        }
        close();
        return std::move(result);
    }
};

contour_path clip_path(std::span<const command> path,rect b,size_t& work)
{
    auto result=boundary{true,true,b.x0,work,{}}.clip(path);
    result=boundary{true,false,b.x1,work,{}}.clip(result);
    result=boundary{false,true,b.y0,work,{}}.clip(result);
    return boundary{false,false,b.y1,work,{}}.clip(result);
}

struct stroke_outline {
    quantapdf_composer_path_operation fill{};
    ~stroke_outline() {quantapdf_ir_stroke_polyline_dispose_v1(&fill);}
};


struct page_builder {
    redaction_page page;
    quantapdf_ir source{};
    std::vector<operation> operations;
    std::vector<contour_path> paths;
    std::vector<quantapdf_composer_image_state> images;
    std::vector<quantapdf_composer_graphics_state> states;
    struct merged_text {
        std::vector<quantapdf_composer_glyph> glyphs;
        std::string unicode;
    };
    std::deque<merged_text> merged;
    struct coverage {rect bounds;double opacity;bool replay=false;};
    std::vector<coverage> clips;
    std::vector<quantapdf_composer_clip_state> rebuilt_clips;
    std::vector<std::vector<quantapdf_composer_clip_id>> clip_members;
    size_t text_index=0;
    size_t remaining_fragments=65536;
    size_t work=QUANTAPDF_COMPOSER_DEFAULT_MAX_OPERATIONS;
    page_builder()=default;
    page_builder(const page_builder&)=delete;
    page_builder& operator=(const page_builder&)=delete;
    ~page_builder() {quantapdf_ir_dispose(&source);}

    void prepare_clips()
    {
        // Source IR publishes each intersection after its children. Fold
        // shared Form bounding boxes once without recursing through the DAG.
        clips.push_back({{0,0,page.geometry.public_width,page.geometry.public_height},1});
        for(auto& clip:std::span(source.resources.clips,source.resources.clip_count)) {
            rect box=clips.front().bounds;
            double opacity=1;
            bool replay=false;
            if(clip.kind==QUANTAPDF_COMPOSER_CLIP_INTERSECTION_INTERNAL) {
                require(clip.member_count==2 && clip.members[0] && clip.members[1] &&
                        clip.members[0]<clips.size() && clip.members[1]<clips.size());
                auto a=clips[clip.members[0]],b=clips[clip.members[1]];
                box=intersection(a.bounds,b.bounds);
                replay=a.replay || b.replay;
                // Replaying an intersection also replays any mask under
                // it. Applying its reduced alpha again would darken edges.
                if(!replay || !a.opacity || !b.opacity)opacity=a.opacity*b.opacity;
            } else if(clip.kind==QUANTAPDF_COMPOSER_CLIP_MASK_GROUP_INTERNAL) {
                // Composer can rebuild numeric transfer functions. Sample
                // tables and calculator programs would copy source bytes.
                require(!clip.transfer_data_bytes);
                for(auto id:std::span(clip.members,clip.member_count))
                    require(id && id<clips.size());
                replay=clip.member_count!=1 || clip.transfer_count || clip.knockout ||
                       clip.backdrop_luminosity!=0 || clips[clip.members[0]].replay;
                if(!replay) {
                    const auto mask=clips[clip.members[0]];
                    box=mask.bounds;
                    opacity=mask.opacity;
                    if(clip.member_opacities)opacity*=clip.member_opacities[0];
                    if(clip.mask_mode==QUANTAPDF_COMPOSER_SOFT_MASK_LUMINOSITY)
                        opacity*=clip.member_luminosities[0];
                }
            } else {
                require(clip.kind==QUANTAPDF_COMPOSER_CLIP_PATH_INTERNAL && identity(clip.transform));
                rect leaf{};
                if(rectangle({clip.commands,clip.command_count},leaf))
                    box=intersection(clips.front().bounds,leaf);
                else replay=true;
            }
            clips.push_back({box,opacity,replay});
        }
    }
    coverage viewport(const operation& op) const
    {
        require(!op.knockout_count);
        if(!op.graphics_state_id)return clips.front();
        const auto& resources=source.resources;
        require(op.graphics_state_id<=resources.graphics_state_count);
        const auto& gs=resources.graphics_states[op.graphics_state_id-1];
        require(!gs.soft_mask_id);
        require(gs.clip_id<clips.size());
        auto result=clips[gs.clip_id];
        result.opacity*=gs.fill_alpha;
        return result;
    }
    void fill(std::span<const rect> pieces,uint32_t argb)
    {
        if(pieces.empty())return;
        require(pieces.size()<=remaining_fragments);
        remaining_fragments-=pieces.size();
        // Resolve all surviving pieces in a single fill so their shared
        // boundaries cannot introduce antialiasing seams.
        auto& c=paths.emplace_back();
        c.reserve(5*pieces.size());
        for(auto b:pieces) {
            c.push_back({QUANTAPDF_COMPOSER_PATH_MOVE_TO,{b.x0,b.y0},{},{}});
            c.push_back({QUANTAPDF_COMPOSER_PATH_LINE_TO,{b.x1,b.y0},{},{}});
            c.push_back({QUANTAPDF_COMPOSER_PATH_LINE_TO,{b.x1,b.y1},{},{}});
            c.push_back({QUANTAPDF_COMPOSER_PATH_LINE_TO,{b.x0,b.y1},{},{}});
            c.push_back({QUANTAPDF_COMPOSER_PATH_CLOSE,{},{},{}});
        }
        operation op{};
        op.kind=QUANTAPDF_COMPOSER_OPERATION_PATH;
        auto& path=op.value.path;
        path.options.fill=1;path.options.fill_argb=argb;
        path.commands=c.data();path.command_count=c.size();
        operations.push_back(op);
    }
    std::vector<rect> subtract(std::vector<rect> pieces)
    {
        std::vector<rect> next;
        for(auto mask:page.regions) {
            require(pieces.size()<=work);work-=pieces.size();
            next.clear();
            for(auto b:pieces) {
                if(!overlaps(b,mask)) {next.push_back(b);continue;}
                auto r=intersection(b,mask);
                if(b.y0<r.y0)next.push_back({b.x0,b.y0,b.x1,r.y0});
                if(r.y1<b.y1)next.push_back({b.x0,r.y1,b.x1,b.y1});
                if(b.x0<r.x0)next.push_back({b.x0,r.y0,r.x0,r.y1});
                if(r.x1<b.x1)next.push_back({r.x1,r.y0,b.x1,r.y1});
            }
            require(next.size()<=remaining_fragments);
            pieces.swap(next);
        }
        return pieces;
    }
    contour_path& cut(std::span<const command> contour,std::span<const rect> pieces)
    {
        auto& clipped=paths.emplace_back();
        for(auto b:pieces) {
            auto piece=clip_path(contour,b,work);
            charge(work,piece.size());
            clipped.insert(clipped.end(),piece.begin(),piece.end());
        }
        return clipped;
    }
    void rebuild_clips()
    {
        if(std::none_of(states.begin(),states.end(),[](auto& s){return s.clip_id!=0;}))return;
        using clip_id=quantapdf_composer_clip_id;
        struct projection {
            bool used=false,root=false;
            clip_id output=0;
            size_t visits=1,cost=0;
        };
        std::vector<projection> map(clips.size());
        auto node_at=[&](clip_id id)->const auto& {return source.resources.clips[id-1];};
        // Only paint states and individual mask paints need their own
        // intersection roots. Prune unused clips before assigning new IDs.
        for(auto& state:states)if(state.clip_id)map[state.clip_id].root=true;
        for(clip_id id=clips.size()-1;id>0;--id) {
            if(!map[id].used && !map[id].root)continue;
            auto& node=node_at(id);
            for(auto child:std::span(node.members,node.member_count)) {
                map[child].used=true;
                if(node.kind==QUANTAPDF_COMPOSER_CLIP_MASK_GROUP_INTERNAL)map[child].root=true;
            }
        }
        const auto pieces=subtract({clips.front().bounds});
        std::vector<clip_id> stack;
        for(clip_id id=1;id<clips.size();++id) {
            auto& info=map[id];
            if(!info.root && (!info.used || node_at(id).kind==QUANTAPDF_COMPOSER_CLIP_INTERSECTION_INTERNAL))
                continue;
            // Borrow numeric mask parameters until synchronous compose.
            // Every reachable path and every child list has new storage.
            auto node=node_at(id);
            if(node.kind==QUANTAPDF_COMPOSER_CLIP_PATH_INTERNAL) {
                auto& contour=cut({node.commands,node.command_count},pieces);
                // A completely erased branch still needs an empty clip.
                // The degenerate segment has zero area under either rule.
                if(contour.empty())contour={{QUANTAPDF_COMPOSER_PATH_MOVE_TO,{},{},{}},
                                            {QUANTAPDF_COMPOSER_PATH_LINE_TO,{},{},{}}};
                node.commands=contour.data();
                node.command_count=contour.size();
                info.cost=node.command_count;
            } else {
                auto& members=clip_members.emplace_back();
                auto append=[&](clip_id child) {
                    auto& part=map[child];
                    require(part.visits<=QUANTAPDF_CLIP_MAX_VISITS-info.visits);
                    info.visits+=part.visits;
                    require(part.cost<=QUANTAPDF_COMPOSER_DEFAULT_MAX_OPERATIONS-info.cost);
                    info.cost+=part.cost;
                    members.push_back(part.output);
                };
                if(node.kind==QUANTAPDF_COMPOSER_CLIP_MASK_GROUP_INTERNAL) {
                    // Keep branch order and the parallel opacity/luminosity arrays.
                    for(auto child:std::span(node.members,node.member_count))append(child);
                } else {
                    // Successive W/W* operations are associative. Flatten
                    // their left-deep source tree without crossing a mask.
                    stack.push_back(id);
                    while(!stack.empty()) {
                        charge(work,1);
                        auto child=stack.back();stack.pop_back();
                        auto& part=node_at(child);
                        if(part.kind==QUANTAPDF_COMPOSER_CLIP_INTERSECTION_INTERNAL) {
                            stack.push_back(part.members[1]);
                            stack.push_back(part.members[0]);
                        } else append(child);
                    }
                }
                node.members=members.data();
                node.member_count=members.size();
            }
            rebuilt_clips.push_back(node);
            info.output=rebuilt_clips.size();
        }
        // Account for repeated emission of a shared clip on every paint.
        for(auto& op:operations)if(op.graphics_state_id) {
            auto id=states[op.graphics_state_id-1].clip_id;
            charge(work,map[id].cost);
        }
        for(auto& state:states)state.clip_id=map[state.clip_id].output;
    }
    void path(operation op,rect view)
    {
        auto& path=op.value.path;
        auto& o=path.options;
        require(!o.fill_paint_id && !o.stroke_paint_id);
        rect box{};
        if(o.fill && !o.stroke && identity(o.transform)) {
            std::span<const command> pending(path.commands,path.command_count);
            std::vector<rect> pieces;
            while(!pending.empty()) {
                auto end=std::find_if(pending.begin()+1,pending.end(),[](auto& c) {
                    return c.kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO;
                });
                const auto n=size_t(end-pending.begin());
                if(!rectangle(pending.first(n),box))break;
                // Multiple subpaths can cancel each other. Admit only
                // nonzero fills with the uniform winding emitted by fill().
                if(n!=path.command_count && (o.fill_rule!=QUANTAPDF_COMPOSER_FILL_NONZERO ||
                   pending[0].point1.x!=box.x0 || pending[0].point1.y!=box.y0 ||
                   pending[1].point1.x!=box.x1))break;
                if(view.x0<view.x1 && view.y0<view.y1 && overlaps(view,box)) {
                    require(pieces.size()<remaining_fragments);
                    pieces.push_back(intersection(view,box));
                }
                pending=pending.subspan(n);
            }
            if(pending.empty()) {
                fill(subtract(std::move(pieces)),o.fill_argb);
                return;
            }
        }
        if(view.x0>=view.x1 || view.y0>=view.y1)return;
        for(auto mask:page.regions)if(contains(mask,view))return;
        box=path_extent(path);
        if(!overlaps(view,box))return;
        op.graphics_state_id=o.graphics_state_id=0;
        if(contains(view,box) && std::none_of(page.regions.begin(),page.regions.end(),
           [&](rect mask){return overlaps(mask,box);})) {
            operations.push_back(op);
            return;
        }
        // Partition the visible bounds first. Overlapping masks cannot
        // double-paint any piece, and their union may cover the whole path.
        auto visible=intersection(view,box);
        if(visible.x0>=visible.x1 || visible.y0>=visible.y1)return;
        auto pieces=subtract({visible});
        if(pieces.empty())return;
        stroke_outline outline;
        if(o.stroke) {
            check(quantapdf_ir_stroke_polyline_outline_v1(&path,
                QUANTAPDF_NATIVE_RASTER_MAX_EDGES,&outline.fill));
            path=outline.fill;
        }
        auto t=o.transform;
        if(!identity(t)) {
            require(o.fill && outline.fill.commands);
            auto map=[&](point& p) {
                p={t.a*p.x+t.c*p.y+t.e,t.b*p.x+t.d*p.y+t.f};
                require(std::isfinite(p.x) && std::isfinite(p.y));
            };
            for(auto& c:std::span(path.commands,path.command_count)) {
                if(c.kind!=QUANTAPDF_COMPOSER_PATH_CLOSE)map(c.point1);
                if(c.kind==QUANTAPDF_COMPOSER_PATH_CUBIC_TO) {map(c.point2);map(c.point3);}
            }
            o.transform={};
        }
        auto& clipped=cut({path.commands,path.command_count},pieces);
        if(clipped.empty())return;
        path.commands=clipped.data();path.command_count=clipped.size();
        operations.push_back(op);
    }
    void image(operation op,rect view)
    {
        const auto b=op.bounds;
        auto& placement=op.value.image;
        require(identity(placement.transform) && b.x0<b.x1 && b.y0<b.y1);
        for(auto mask:page.regions)if(contains(mask,b))return;
        require(contains(view,b) && placement.image_id &&
                placement.image_id<=source.resources.image_count);
        // Ordered source IR owns a separate decoded buffer for each invocation,
        // including repeated uses of the same XObject. No encoded bytes survive.
        auto image=source.resources.images[placement.image_id-1];
        require(image.format==QUANTAPDF_COMPOSER_IMAGE_FORMAT_RAW &&
                !image.interpolate && (image.components==1 || image.components==3) &&
                image.width && image.height && image.data &&
                image.size==size_t(image.width)*image.height*image.components);
        if(image.has_alpha) {
            require(!image.mask_interpolate && image.mask_bits<=8 &&
                    (!image.mask_width || (image.mask_width==image.width && image.mask_height==image.height)) &&
                    image.alpha_size==size_t(image.width)*image.height);
            // Transparent pixels can still contain an extractable color.
            for(size_t i=0;i<image.alpha_size;++i)if(!image.alpha_data[i])
                std::memset(image.data+i*image.components,0,image.components);
        }
        const double dx=image.width/(b.x1-b.x0),dy=image.height/(b.y1-b.y0);
        require(std::isfinite(dx) && std::isfinite(dy));
        for(auto mask:page.regions)if(overlaps(mask,b)) {
            const auto r=intersection(mask,b);
            const size_t x0=size_t(std::floor((r.x0-b.x0)*dx));
            const size_t y0=size_t(std::floor((r.y0-b.y0)*dy));
            const size_t x1=std::min<size_t>(image.width,size_t(std::ceil((r.x1-b.x0)*dx)));
            const size_t y1=std::min<size_t>(image.height,size_t(std::ceil((r.y1-b.y0)*dy)));
            require(x0<x1 && y0<y1);
            for(size_t y=y0;y<y1;++y) {
                std::memset(image.data+(y*image.width+x0)*image.components,0,(x1-x0)*image.components);
                if(image.has_alpha)std::memset(image.alpha_data+y*image.width+x0,0,x1-x0);
            }
        }
        if(image.has_alpha && std::none_of(image.alpha_data,image.alpha_data+image.alpha_size,
                                           [](unsigned char v){return v!=0;}))return;
        images.push_back(image);
        placement.image_id=quantapdf_composer_image_id(images.size());
        op.graphics_state_id=placement.options.graphics_state_id=0;
        operations.push_back(op);
    }
    void text(const operation& op,rect view)
    {
        require(text_index<page.runs.size());
        auto& glyphs=page.runs[text_index++];
        if(glyphs.empty())return;
        const bool combine=op.value.text_outlines.merge_glyph_coverage && glyphs.size()>1;
        if(combine)merged.emplace_back();
        for(auto& g:glyphs) {
            require(contains(view,g.ink));
            if(combine) {
                // A transparent knockout text object must be painted once,
                // including where glyph outlines overlap. Express positions
                // in the first glyph's em basis and keep one BT/ET pair.
                const auto t=glyphs.front().em;
                const double det=t.a*t.d-t.b*t.c;
                require(det!=0 && std::isfinite(det) && g.face==glyphs.front().face &&
                        g.em.a==t.a && g.em.b==t.b && g.em.c==t.c && g.em.d==t.d);
                double dx=g.em.e-t.e,dy=g.em.f-t.f;
                auto glyph=g.glyph;
                const double x=1000*(t.d*dx-t.c*dy)/det,y=1000*(t.a*dy-t.b*dx)/det;
                require(std::abs(x)<=FLT_MAX && std::abs(y)<=FLT_MAX);
                glyph.x_offset=float(x);glyph.y_offset=float(y);
                require(std::abs((t.a*glyph.x_offset+t.c*glyph.y_offset)/1000-dx)<0.0001 &&
                        std::abs((t.b*glyph.x_offset+t.d*glyph.y_offset)/1000-dy)<0.0001);
                auto& block=merged.back();
                glyph.unicode_offset=uint32_t(block.unicode.size());
                block.unicode+=g.text;
                block.glyphs.push_back(glyph);
                if(&g!=&glyphs.back())continue;
            }
            operation item{};
            item.kind=QUANTAPDF_COMPOSER_OPERATION_GLYPH_RUN;
            auto& run=item.value.glyph_run;
            if(combine) {
                auto& block=merged.back();
                run.glyphs=block.glyphs.data();run.glyph_count=block.glyphs.size();
                run.unicode_utf8=block.unicode.data();run.unicode_size=block.unicode.size();
                run.transform=glyphs.front().em;
            } else {
                run.glyphs=&g.glyph;run.glyph_count=1;
                run.unicode_utf8=g.text.data();run.unicode_size=g.text.size();
                run.transform=g.em;
            }
            run.options={sizeof(run.options),g.face,1.0f,op.value.text_outlines.argb,0};
            operations.push_back(item);
        }
    }
    void append(QPDF& destination,size_t& remaining,size_t& font_serial)
    {
        prepare_clips();
        std::vector<quantapdf_composer_graphics_state_id> ids(source.resources.graphics_state_count);
        for(auto const& op:std::span(source.operations,source.operation_count)) {
            auto [view,opacity,replay]=viewport(op);
            const auto *gs=op.graphics_state_id?
                &source.resources.graphics_states[op.graphics_state_id-1]:nullptr;
            if(opacity==0) {
                if(op.kind==QUANTAPDF_COMPOSER_OPERATION_TEXT_OUTLINES) {
                    require(text_index<page.runs.size() && page.runs[text_index].empty());
                    ++text_index;
                }
                continue;
            }
            const size_t first=operations.size();
            switch(op.kind) {
            case QUANTAPDF_COMPOSER_OPERATION_TEXT_OUTLINES:text(op,view);break;
            case QUANTAPDF_COMPOSER_OPERATION_IMAGE:image(op,view);break;
            case QUANTAPDF_COMPOSER_OPERATION_PATH:path(op,view);break;
            default:throw rejected{QUANTAPDF_ERROR_UNSUPPORTED};
            }
            if(!gs || first==operations.size() ||
               (!replay && opacity==1 && gs->blend_mode==QUANTAPDF_COMPOSER_BLEND_NORMAL))continue;
            // Source IR projects the effective alpha for each individual
            // fill or stroke into fill_alpha. Retain unresolved clip IDs.
            auto& id=ids[op.graphics_state_id-1];
            if(!id) {
                auto state=*gs;
                if(!replay)state.clip_id=0;
                state.fill_alpha=opacity;
                state.stroke_alpha=float(opacity);
                require(state.stroke_alpha>0);
                states.push_back(state);
                id=quantapdf_composer_graphics_state_id(states.size());
            }
            for(size_t j=first;j<operations.size();++j)operations[j].graphics_state_id=id;
        }
        require(text_index==page.runs.size());
        for(auto mask:page.regions)fill({&mask,1},0xff000000u);
        require(operations.size()<=QUANTAPDF_COMPOSER_DEFAULT_MAX_OPERATIONS);
        rebuild_clips();
        std::vector<std::vector<unsigned char>> programs(page.faces.size());
        std::vector<quantapdf_composer_font_state> fonts;
        for(auto const& face:page.faces) {
            auto& bytes=programs[fonts.size()];
            check(build_outline_font(font_serial++,face.fs_type,face.units,
                                     face.ascent,face.descent,face.glyphs,bytes));
            fonts.push_back({bytes.data(),bytes.size()});
        }
        // A synchronous, borrowed Composer view. Only freshly rebuilt font
        // programs and sanitized per-use image samples enter its registry.
        quantapdf_ir output{};
        output.pages=source.pages;output.page_count=1;
        output.pages[0].suppress_background=1;
        output.operations=operations.data();output.operation_count=operations.size();
        output.resources.images=images.data();
        output.resources.image_capacity=output.resources.image_count=images.size();
        output.resources.fonts=fonts.data();
        output.resources.font_capacity=output.resources.font_count=fonts.size();
        output.resources.graphics_states=states.data();
        output.resources.graphics_state_capacity=output.resources.graphics_state_count=states.size();
        output.resources.clips=rebuilt_clips.data();
        output.resources.clip_capacity=output.resources.clip_count=rebuilt_clips.size();
        unsigned char *data=nullptr;
        size_t size=0;
        check(quantapdf_qpdf_compose(&output,&data,&size));
        std::unique_ptr<unsigned char,decltype(&std::free)> bytes(data,std::free);
        require(size<=remaining);remaining-=size;
        QPDF fresh;
        fresh.processMemoryFile("redacted page",reinterpret_cast<char const*>(data),size);
        fresh.setImmediateCopyFrom(true);
        auto rebuilt=fresh.getAllPages().at(0);
        if(!states.empty())rebuilt.replaceKey("/Group",QPDFObjectHandle::parse(
            "<< /S /Transparency /I true /CS /DeviceRGB >>"));
        destination.addPage(rebuilt,false);
        require(!fresh.anyWarnings() && !destination.anyWarnings(),QUANTAPDF_ERROR_BACKEND);
    }
};
}

static quantapdf_status rebuild_redacted_pdf(QPDF& source,QPDF& destination,int page_count,
    std::span<const quantapdf_pdf_redaction> regions,const quantapdf_qpdf_page_limits& limits)
{
    if(page_count<=0 || size_t(page_count)>QUANTAPDF_COMPOSER_DEFAULT_MAX_PAGES)
        return QUANTAPDF_ERROR_UNSUPPORTED;
    size_t remaining=QUANTAPDF_COMPOSER_DEFAULT_MAX_RESOURCE_BYTES,font_serial=0;
    try {
        for(int i=0;i<page_count;++i) {
            page_builder builder;
            for(auto r:regions)if(r.page_index==i)builder.page.regions.push_back(r.bounds);
            check(read_redaction_page(source,i,limits,builder.page,builder.source));
            builder.append(destination,remaining,font_serial);
        }
        return QUANTAPDF_OK;
    } catch(rejected const& error) {return error.status;}
}
}

extern "C" quantapdf_status quantapdf_qpdf_redact(
    quantapdf_qpdf_edit *edit,int page_count,const quantapdf_pdf_redaction *regions,
    size_t region_count,const quantapdf_qpdf_page_limits *limits,
    unsigned char **data,size_t *size)
{
    QPDF *source;
    *data=nullptr;
    *size=0;
    auto status=quantapdf_qpdf_borrow_edit(edit,&source);
    if(status!=QUANTAPDF_OK)return status;
    try {
        QPDF destination;
        destination.emptyPDF();
        status=quantapdf::detail::rebuild_redacted_pdf(*source,destination,page_count,
            {regions,region_count},*limits);
        if(status!=QUANTAPDF_OK)return status;
        return quantapdf_qpdf_write_memory(destination,data,size,nullptr,"1.4");
    } catch(QPDFExc const& e) {
        return quantapdf_status_from_qpdf(e);
    } catch(std::bad_alloc const&) {
        return QUANTAPDF_ERROR_NOMEM;
    } catch(std::length_error const&) {
        return QUANTAPDF_ERROR_UNSUPPORTED;
    } catch(...) {
        return QUANTAPDF_ERROR_BACKEND;
    }
}

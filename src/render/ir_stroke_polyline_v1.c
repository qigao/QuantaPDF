#include "render/ir_stroke_polyline_v1.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define QP_STROKE_POINTS 1024u
#define QP_STROKE_COMMANDS (QP_STROKE_POINTS * 10u)
#define QP_STROKE_COORD 1000000.0
#define QP_DASH_ITEMS 64u
#define QP_DASH_WORK 65536u
#define QP_DASH_BISECTIONS 48u
#define QP_DASH_LENGTH_ERROR (1.0/512.0)
#define QP_DASH_RELATIVE_ERROR (1.0/64.0)
#define QP_ARC_SEGMENTS 512u
#define QP_ARC_CHORD_ERROR (1.0/64.0)
#define QP_ARC_FLOAT_ERROR (1.0/128.0)
#define QP_CURVE_DEPTH 16u
#define QP_CURVE_WORK 65536u
#define QP_CURVE_ERROR (1.0/32.0)
#define QP_PI 3.14159265358979323846

typedef struct stroke_point { double x, y; } stroke_point;
typedef struct stroke_builder {
    quantapdf_composer_path_command *commands;
    size_t count, edges, max_edges, dash_work, curve_work, curve_segments;
    size_t curve_count;
    const quantapdf_composer_path_operation *source;
    double dash_period, dash_error, arc_scale;
    const quantapdf_composer_path_options *options;
    const quantapdf_affine_transform *hairline_map;
} stroke_builder;

static int valid_point(stroke_point p)
{
    return isfinite(p.x) && isfinite(p.y) &&
        fabs(p.x) <= QP_STROKE_COORD && fabs(p.y) <= QP_STROKE_COORD;
}
static int same_point(stroke_point a, stroke_point b)
{ return a.x == b.x && a.y == b.y; }

/* Equal orientation makes nonzero winding a union of stroke pieces, even
 * at self intersections. A reflected CTM reverses every piece together. */
static quantapdf_status polygon(stroke_builder *b, stroke_point *p, size_t n)
{
    double area = 0.0;
    if (n > b->max_edges - b->edges ||
        n + 1u > QP_STROKE_COMMANDS - b->count)
        return QUANTAPDF_ERROR_UNSUPPORTED;
    for (size_t i = 0; i < n; ++i) {
        if (!valid_point(p[i]) || (b->curve_count &&
            hypot((double)(float)p[i].x-p[i].x,(double)(float)p[i].y-p[i].y)*b->arc_scale>QP_ARC_FLOAT_ERROR))
            return QUANTAPDF_ERROR_UNSUPPORTED;
        /* The Composer path boundary stores floats. Check that the emitted
         * polygon still has an area at that precision, not just in double. */
        p[i].x = (float)p[i].x; p[i].y = (float)p[i].y;
    }
    for (size_t i = 1; i + 1u < n; ++i)
        area += (p[i].x-p[0].x)*(p[i+1u].y-p[0].y) -
                (p[i].y-p[0].y)*(p[i+1u].x-p[0].x);
    if (!isfinite(area) || area == 0.0) return QUANTAPDF_ERROR_UNSUPPORTED;
    for (size_t i = 0; i < n; ++i) {
        size_t j = area > 0.0 ? i : n-1u-i;
        quantapdf_composer_path_command *c = &b->commands[b->count++];
        c->kind = i == 0 ? QUANTAPDF_COMPOSER_PATH_MOVE_TO : QUANTAPDF_COMPOSER_PATH_LINE_TO;
        c->point1 = (quantapdf_point){(float)p[j].x,(float)p[j].y};
    }
    b->commands[b->count++].kind = QUANTAPDF_COMPOSER_PATH_CLOSE;
    b->edges += n;
    return QUANTAPDF_OK;
}
static int default_transform(const quantapdf_affine_transform *t)
{
    return t->a==0 && t->b==0 && t->c==0 && t->d==0 && t->e==0 && t->f==0;
}

/* Frobenius norm bounds all linear magnification, including shear and the
 * final FIT grid. Translation does not amplify chord/float error. */
static double arc_scale(const quantapdf_composer_path_options *o,const double *device)
{
    double a=1,b=0,c=0,d=1;
    {
        const quantapdf_affine_transform *t=&o->transform;
        if(!default_transform(t)) {
            if(!isfinite(t->e) || !isfinite(t->f) || fabs(t->e)>QP_STROKE_COORD || fabs(t->f)>QP_STROKE_COORD) return 0;
            a=t->a; b=t->b; c=t->c; d=t->d;
        }
    }
    if(device) {
        const double aa=a,bb=b,cc=c,dd=d;
        a=aa*device[0]+bb*device[2]; b=aa*device[1]+bb*device[3];
        c=cc*device[0]+dd*device[2]; d=cc*device[1]+dd*device[3];
    }
    if(!isfinite(a) || !isfinite(b) || !isfinite(c) || !isfinite(d) ||
        fabs(a)>QP_STROKE_COORD || fabs(b)>QP_STROKE_COORD ||
        fabs(c)>QP_STROKE_COORD || fabs(d)>QP_STROKE_COORD || a*d-b*c==0.0) return 0;
    return hypot(hypot(a,b),hypot(c,d));
}
static quantapdf_status arc_sector(stroke_builder *b,stroke_point at,
    stroke_point start,stroke_point end,double angle)
{
    stroke_point p[QP_ARC_SEGMENTS+2u];
    size_t steps=2u;
    double r=(double)b->options->stroke_width/2.0;
    /* 1-cos(t/2) <= t*t/8 bounds sagitta without inverse trig cancellation. */
    double bound=r*b->arc_scale*angle*angle/8.0;
    while(steps<QP_ARC_SEGMENTS && bound/((double)steps*(double)steps)>QP_ARC_CHORD_ERROR) steps*=2u;
    if(bound/((double)steps*(double)steps)>QP_ARC_CHORD_ERROR) return QUANTAPDF_ERROR_UNSUPPORTED;
    p[0]=at;
    for(size_t i=0;i<=steps;++i) {
        double theta=angle*(double)i/(double)steps;
        stroke_point unit=i==0u ? start : i==steps ? end :
            (stroke_point){start.x*cos(theta)-start.y*sin(theta),start.x*sin(theta)+start.y*cos(theta)};
        p[i+1u]=(stroke_point){at.x+r*unit.x,at.y+r*unit.y};
    }
    for(size_t i=0;i<steps+2u;++i) {
        if(!valid_point(p[i]) || hypot((double)(float)p[i].x-p[i].x,
            (double)(float)p[i].y-p[i].y)*b->arc_scale>QP_ARC_FLOAT_ERROR)
            return QUANTAPDF_ERROR_UNSUPPORTED;
    }
    return polygon(b,p,steps+2u);
}
static quantapdf_status round_cap(stroke_builder *b,stroke_point at,stroke_point u,int start)
{
    stroke_point normal={-u.y,u.x},opposite={u.y,-u.x};
    return arc_sector(b,at,normal,opposite,start ? QP_PI : -QP_PI);
}
static int direction(stroke_point a, stroke_point b, stroke_point *u)
{
    double dx=b.x-a.x, dy=b.y-a.y, length=hypot(dx,dy);
    if (!isfinite(length) || length == 0.0) return 0;
    *u=(stroke_point){dx/length,dy/length}; return 1;
}
static quantapdf_status segment(stroke_builder *b,stroke_point a,
    stroke_point z,int start_cap,int end_cap)
{
    stroke_point u,p[4];
    double hw=(double)b->options->stroke_width/2.0;
    if (!direction(a,z,&u)) return QUANTAPDF_ERROR_UNSUPPORTED;
    if (b->options->line_cap == QUANTAPDF_COMPOSER_LINE_CAP_SQUARE) {
        if (start_cap) { a.x-=u.x*hw; a.y-=u.y*hw; }
        if (end_cap) { z.x+=u.x*hw; z.y+=u.y*hw; }
    }
    p[0]=(stroke_point){a.x-u.y*hw,a.y+u.x*hw};
    p[1]=(stroke_point){z.x-u.y*hw,z.y+u.x*hw};
    p[2]=(stroke_point){z.x+u.y*hw,z.y-u.x*hw};
    p[3]=(stroke_point){a.x+u.y*hw,a.y-u.x*hw};
    quantapdf_status status=polygon(b,p,4u);
    if(status!=QUANTAPDF_OK) return status;
    if(b->options->line_cap==QUANTAPDF_COMPOSER_LINE_CAP_ROUND) {
        if(start_cap) { status=round_cap(b,a,u,1); if(status!=QUANTAPDF_OK) return status; }
        if(end_cap) return round_cap(b,z,u,0);
    }
    return QUANTAPDF_OK;
}
static quantapdf_status join_directions(stroke_builder *b,stroke_point at,
    stroke_point u,stroke_point v)
{
    stroke_point p[4];
    double cross,dot,side,hw=(double)b->options->stroke_width/2.0;
    cross=u.x*v.y-u.y*v.x; dot=u.x*v.x+u.y*v.y;
    if (cross == 0.0) {
        /* Collinear continuation needs no wedge. Exact reversal/cusps retain
         * an explicit refusal until their degenerate semantics are qualified. */
        return dot > 0.0 ? QUANTAPDF_OK : QUANTAPDF_ERROR_UNSUPPORTED;
    }
    side=cross > 0.0 ? -1.0 : 1.0;
    if(b->options->line_join==QUANTAPDF_COMPOSER_LINE_JOIN_ROUND) {
        stroke_point first={-u.y*side,u.x*side},last={-v.y*side,v.x*side};
        return arc_sector(b,at,first,last,atan2(cross,dot));
    }
    p[0]=at;
    p[1]=(stroke_point){at.x-u.y*hw*side,at.y+u.x*hw*side};
    p[2]=(stroke_point){at.x-v.y*hw*side,at.y+v.x*hw*side};
    if (b->options->line_join == QUANTAPDF_COMPOSER_LINE_JOIN_MITER) {
        double t=((p[2].x-p[1].x)*v.y-(p[2].y-p[1].y)*v.x)/cross;
        stroke_point m={p[1].x+t*u.x,p[1].y+t*u.y};
        double ratio=hypot(m.x-at.x,m.y-at.y)/hw;
        if (!isfinite(ratio)) return QUANTAPDF_ERROR_UNSUPPORTED;
        if (ratio <= b->options->miter_limit) {
            p[3]=p[2]; p[2]=m; return polygon(b,p,4u);
        }
    }
    return polygon(b,p,3u);
}
static quantapdf_status join(stroke_builder *b,stroke_point a,
    stroke_point at,stroke_point z)
{
    stroke_point u,v;
    if(!direction(a,at,&u) || !direction(at,z,&v)) return QUANTAPDF_ERROR_UNSUPPORTED;
    return join_directions(b,at,u,v);
}
/* Caps are separate equal-orientation pieces. Each dash remains an open
 * fragment, including coincident endpoints at an authored closed seam. */
static quantapdf_status dash_cap(stroke_builder *b,stroke_point at,
    stroke_point u,int start)
{
    stroke_point p[4];
    double hw=(double)b->options->stroke_width/2.0;
    double sign=start ? -1.0 : 1.0;
    if(b->options->line_cap==QUANTAPDF_COMPOSER_LINE_CAP_BUTT) return QUANTAPDF_OK;
    if(b->options->line_cap==QUANTAPDF_COMPOSER_LINE_CAP_ROUND) return round_cap(b,at,u,start);
    p[0]=(stroke_point){at.x-u.y*hw,at.y+u.x*hw};
    p[1]=(stroke_point){p[0].x+sign*u.x*hw,p[0].y+sign*u.y*hw};
    p[2]=(stroke_point){at.x+u.y*hw+sign*u.x*hw,at.y-u.x*hw+sign*u.y*hw};
    p[3]=(stroke_point){at.x+u.y*hw,at.y-u.x*hw};
    return polygon(b,p,4u);
}
static quantapdf_status zero_length_subpath(stroke_builder *b,stroke_point at)
{
    quantapdf_status status;
    if(b->source->dash_count!=0u) return QUANTAPDF_ERROR_UNSUPPORTED;
    /* ISO 32000-1 §8.5.3.2: a degenerate stroked subpath is painted only
     * for round caps. Butt/projecting-square caps have no determinate
     * orientation and therefore produce no output. */
    if(b->options->line_cap!=QUANTAPDF_COMPOSER_LINE_CAP_ROUND)
        return QUANTAPDF_OK;
    status=arc_sector(b,at,(stroke_point){1,0},(stroke_point){0,1},QP_PI/2.0);
    if(status!=QUANTAPDF_OK) return status;
    status=arc_sector(b,at,(stroke_point){0,1},(stroke_point){-1,0},QP_PI/2.0);
    if(status!=QUANTAPDF_OK) return status;
    status=arc_sector(b,at,(stroke_point){-1,0},(stroke_point){0,-1},QP_PI/2.0);
    if(status!=QUANTAPDF_OK) return status;
    return arc_sector(b,at,(stroke_point){0,-1},(stroke_point){1,0},QP_PI/2.0);
}

static quantapdf_status subpath(stroke_builder *b,stroke_point *p,size_t n,int closed)
{
    quantapdf_status status;
    if (closed && n > 1u && same_point(p[0],p[n-1u])) --n;
    /* Closing a single-point linear subpath still counts as a degenerate
     * stroke, including authored coincident LINEs collapsed to that point. */
    if (closed && n==1u) return zero_length_subpath(b,p[0]);
    /* The exact terminal A→B→A open return shares one centerline strip.
     * Its start and end caps at A coincide geometrically for all three
     * cap styles, so emit exactly one start cap at A. A finite miter limit
     * makes the 180-degree cusp at B fall back to bevel; never invent an
     * end cap at B. */
    if(!closed && n==3u && same_point(p[0],p[2]) &&
        !same_point(p[0],p[1])) {
        stroke_point u;
        if(!direction(p[0],p[1],&u)) return QUANTAPDF_ERROR_UNSUPPORTED;
        status=segment(b,p[0],p[1],1,0);
        if(status!=QUANTAPDF_OK) return status;
        return b->options->line_join==QUANTAPDF_COMPOSER_LINE_JOIN_ROUND ?
            round_cap(b,p[1],u,0) : QUANTAPDF_OK;
    }
    /* A two-distinct-point closed path traces one segment in both
     * directions. With bevel joins the return adds no coverage beyond the
     * butt-ended centerline strip; with round joins each end is a bounded
     * semicircle. Caps are irrelevant because the subpath is closed. */
    if(closed && n==2u) {
        stroke_point u;
        if(!direction(p[0],p[1],&u)) return QUANTAPDF_ERROR_UNSUPPORTED;
        status=segment(b,p[0],p[1],0,0);
        if(status!=QUANTAPDF_OK) return status;
        if(b->options->line_join==QUANTAPDF_COMPOSER_LINE_JOIN_ROUND) {
            status=round_cap(b,p[0],u,1);
            if(status!=QUANTAPDF_OK) return status;
            return round_cap(b,p[1],u,0);
        }
        return QUANTAPDF_OK;
    }
    if (n < (closed ? 3u : 2u)) return QUANTAPDF_ERROR_UNSUPPORTED;
    size_t segments=closed ? n : n-1u;
    for (size_t i=0;i<segments;++i) {
        status=segment(b,p[i],p[(i+1u)%n],!closed && i==0,!closed && i+1u==segments);
        if (status != QUANTAPDF_OK) return status;
    }
    for (size_t i=closed ? 0u : 1u;i<(closed ? n : n-1u);++i) {
        status=join(b,p[(i+n-1u)%n],p[i],p[(i+1u)%n]);
        if (status != QUANTAPDF_OK) return status;
    }
    return QUANTAPDF_OK;
}

static stroke_point interpolate(stroke_point a,stroke_point z,double t)
{
    return (stroke_point){a.x+(z.x-a.x)*t,a.y+(z.y-a.y)*t};
}

/* The right half may overwrite the input. */
static void split_cubic(const stroke_point *p,double t,stroke_point *left,stroke_point *right)
{
    stroke_point a=interpolate(p[0],p[1],t),m=interpolate(p[1],p[2],t);
    stroke_point z=interpolate(p[2],p[3],t);
    stroke_point u=interpolate(a,m,t),v=interpolate(m,z,t);
    left[0]=p[0]; left[1]=a; left[2]=u; left[3]=interpolate(u,v,t);
    right[3]=p[3]; right[2]=z; right[1]=v; right[0]=left[3];
}

static int convex_quad(const stroke_point *p)
{
    double sign=0;
    for(size_t i=0;i<4u;++i) {
        stroke_point a=p[i],z=p[(i+1u)%4u],q=p[(i+2u)%4u];
        double cross=(z.x-a.x)*(q.y-z.y)-(z.y-a.y)*(q.x-z.x);
        if(!isfinite(cross) || cross==0.0 || (sign!=0.0 && (cross>0.0)!=(sign>0.0))) return 0;
        sign=cross;
    }
    return 1;
}
/* Certify the entire normal strip, not just its centerline. Derivative
 * controls share a forward cone, so the tangent cannot vanish in the open
 * interval. The same-parameter center/normal bounds are documented in the
 * conformance contract. Artificial vertices share exact tangent cross-sections. */
static int curve_leaf(stroke_builder *b,const stroke_point *p,
    stroke_point first,stroke_point last,stroke_point *quad)
{
    stroke_point u,d[3]; double m[3],slope=0.0,center,normal;
    const double hw=(double)b->options->stroke_width/2.0;
    if(!direction(p[0],p[3],&u)) return 0;
    for(size_t i=0;i<3u;++i) {
        d[i]=(stroke_point){p[i+1u].x-p[i].x,p[i+1u].y-p[i].y};
        m[i]=hypot(d[i].x,d[i].y);
        if(m[i]>0.0) {
            double along=d[i].x*u.x+d[i].y*u.y;
            if(along<=0.0) return 0;
            slope=fmax(slope,fabs(d[i].x*u.y-d[i].y*u.x)/along);
        }
    }
    stroke_point ends[2]={first,last};
    for(size_t i=0;i<2u;++i) {
        double along=ends[i].x*u.x+ends[i].y*u.y;
        if(along<=0.0) return 0;
        slope=fmax(slope,fabs(ends[i].x*u.y-ends[i].y*u.x)/along);
    }
    center=fmax(hypot(p[1].x-(2.0*p[0].x+p[3].x)/3.0,p[1].y-(2.0*p[0].y+p[3].y)/3.0),
                hypot(p[2].x-(p[0].x+2.0*p[3].x)/3.0,p[2].y-(p[0].y+2.0*p[3].y)/3.0));
    if(slope==0.0) center=0.0; /* A monotone collinear curve is exactly a line. */
    normal=2.0*slope;
    const size_t i=m[0]>0.0 ? 0u : 1u,j=m[2]>0.0 ? 2u : 1u;
    if(m[i]>0.0 && m[j]>0.0) {
        stroke_point a={d[i].x/m[i],d[i].y/m[i]},z={d[j].x/m[j],d[j].y/m[j]};
        double delta=hypot(a.x-z.x,a.y-z.y);
        double endpoint=fmax(hypot(a.x-first.x,a.y-first.y),hypot(z.x-last.x,z.y-last.y));
        double deviation;
        if(i==0u && j==2u) {
            double k=hypot(d[1].x-(m[0]*z.x+m[2]*a.x)/2.0,
                           d[1].y-(m[0]*z.y+m[2]*a.y)/2.0);
            deviation=k/fmin(m[0],m[2]);
        } else {
            /* For v/y, cancel t or (1-t) from the derivative. The remaining
             * linear blend has positive weights. Removing their variation
             * shifts the unit-vector blend by at most the bound below. */
            double u0=i==1u ? 2.0*m[i] : m[i],u1=j==1u ? 2.0*m[j] : m[j];
            deviation=delta*fabs(u0-u1)/(4.0*fmin(u0,u1));
        }
        normal=fmin(normal,delta*delta/4.0+deviation+endpoint);
    }
    if(!isfinite(center+hw*normal) || (center+hw*normal)*b->arc_scale>QP_CURVE_ERROR) return 0;
    quad[0]=(stroke_point){p[0].x-hw*first.y,p[0].y+hw*first.x};
    quad[1]=(stroke_point){p[3].x-hw*last.y,p[3].y+hw*last.x};
    quad[2]=(stroke_point){p[3].x+hw*last.y,p[3].y-hw*last.x};
    quad[3]=(stroke_point){p[0].x+hw*first.y,p[0].y-hw*first.x};
    if(!convex_quad(quad)) return 0;
    stroke_point stored[4];
    for(size_t i=0;i<4u;++i) stored[i]=(stroke_point){(float)quad[i].x,(float)quad[i].y};
    return convex_quad(stored);
}
static quantapdf_status cubic_strip(stroke_builder *b,const stroke_point *p,
    stroke_point first,stroke_point last,unsigned depth)
{
    stroke_point quad[4];
    if(++b->curve_work>QP_CURVE_WORK) return QUANTAPDF_ERROR_UNSUPPORTED;
    if(curve_leaf(b,p,first,last,quad)) {
        if(++b->curve_segments>QP_STROKE_POINTS) return QUANTAPDF_ERROR_UNSUPPORTED;
        return polygon(b,quad,4u);
    }
    if(depth>=QP_CURVE_DEPTH) return QUANTAPDF_ERROR_UNSUPPORTED;
    stroke_point left[4],right[4],tangent;
    split_cubic(p,.5,left,right);
    if(!direction(left[2],right[1],&tangent)) return QUANTAPDF_ERROR_UNSUPPORTED;
    quantapdf_status status=cubic_strip(b,left,first,tangent,depth+1u);
    if(status!=QUANTAPDF_OK) return status;
    return cubic_strip(b,right,tangent,last,depth+1u);
}
typedef struct dash_cursor {
    size_t index,logical;
    double remain,endpoint_error;
    int active;
} dash_cursor;

/* A MOVE restarts the pattern. Odd arrays repeat twice before the on/off
 * state repeats. A zero entry at the initial phase is still a real dash. */
static quantapdf_status dash_begin(stroke_builder *b,dash_cursor *s)
{
    const quantapdf_composer_path_operation *src=b->source;
    double phase=fmod((double)src->dash_phase,b->dash_period);
    s->logical=src->dash_count*(src->dash_count%2u ? 2u : 1u);
    while(phase>0.0 && phase>=src->dash_lengths[s->index%src->dash_count]) {
        if(++b->dash_work>QP_DASH_WORK) return QUANTAPDF_ERROR_UNSUPPORTED;
        phase-=src->dash_lengths[s->index%src->dash_count];
        s->index=(s->index+1u)%s->logical;
    }
    s->remain=(double)src->dash_lengths[s->index%src->dash_count]-phase;
    return QUANTAPDF_OK;
}

static void dash_next(const stroke_builder *b,dash_cursor *s)
{
    s->index=(s->index+1u)%s->logical;
    s->remain=b->source->dash_lengths[s->index%b->source->dash_count];
}

/* Keep the uncut tail of the authored segment across length subdivisions.
 * Only actual dash boundaries split the geometry sent to cubic_strip. */
typedef struct dash_segment {
    stroke_point tail[4],first,last;
    double start;
    int cubic;
} dash_segment;

static double distance_between(stroke_point a,stroke_point z)
{
    return hypot(z.x-a.x,z.y-a.y);
}

static double cubic_length(const stroke_point *p,double *gap)
{
    double chord=distance_between(p[0],p[3]);
    double polygon_length=distance_between(p[0],p[1])+distance_between(p[1],p[2])+
        distance_between(p[2],p[3]);
    *gap=fmax(0.0,polygon_length-chord);
    return chord+0.5*(*gap);
}

/* Each prefix of an accepted leaf inherits its length bracket. Invert
 * distance inside that leaf by bisection, including nonuniform speed. */
static quantapdf_status dash_parameter(stroke_builder *b,const stroke_point *p,
    double distance,double *t)
{
    double lo=0.0,hi=1.0;
    for(unsigned i=0;i<QP_DASH_BISECTIONS;++i) {
        stroke_point left[4],right[4];
        double gap,mid=(lo+hi)*.5;
        if(++b->dash_work>QP_DASH_WORK) return QUANTAPDF_ERROR_UNSUPPORTED;
        split_cubic(p,mid,left,right);
        double length=cubic_length(left,&gap);
        if(length==distance) { *t=mid; return QUANTAPDF_OK; }
        if(length<distance) lo=mid;
        else hi=mid;
    }
    *t=(lo+hi)*.5;
    return QUANTAPDF_OK;
}

static quantapdf_status dash_piece(stroke_builder *b,dash_cursor *s,
    dash_segment *d,double end,int boundary)
{
    stroke_point left[4],first=d->first,last=d->last;
    const stroke_point *piece=d->tail;
    quantapdf_status status;
    if(!(end>d->start)) return QUANTAPDF_ERROR_UNSUPPORTED;
    if(end<1.0) {
        double t=(end-d->start)/(1.0-d->start);
        if(d->cubic) {
            split_cubic(d->tail,t,left,d->tail);
            if(!direction(left[2],d->tail[1],&last)) return QUANTAPDF_ERROR_UNSUPPORTED;
        } else {
            left[0]=d->tail[0];
            left[3]=d->tail[0]=interpolate(left[0],d->tail[3],t);
        }
        piece=left;
    }
    if(s->index%2u==0u) {
        if(!s->active) {
            status=dash_cap(b,piece[0],first,1);
            if(status!=QUANTAPDF_OK) return status;
        }
        status=d->cubic ? cubic_strip(b,piece,first,last,0u) :
            segment(b,piece[0],piece[3],0,0);
        if(status!=QUANTAPDF_OK) return status;
        if(boundary) {
            status=dash_cap(b,piece[3],last,0);
            if(status!=QUANTAPDF_OK) return status;
        }
        s->active=!boundary;
    }
    d->first=last;
    d->start=end;
    return QUANTAPDF_OK;
}

static quantapdf_status dash_leaf(stroke_builder *b,dash_cursor *s,
    dash_segment *d,const stroke_point *p,double lo,double hi,double length)
{
    double offset=0.0;
    while(offset<length) {
        quantapdf_status status;
        if(++b->dash_work>QP_DASH_WORK) return QUANTAPDF_ERROR_UNSUPPORTED;
        /* Consume zero dashes only where the path continues. A terminal
         * zero dash lies outside the half-open interval of the subpath. */
        if(s->remain==0.0) {
            if(s->index%2u==0u) {
                status=dash_cap(b,d->tail[0],d->first,1);
                if(status!=QUANTAPDF_OK) return status;
                status=dash_cap(b,d->tail[0],d->first,0);
                if(status!=QUANTAPDF_OK) return status;
            }
            dash_next(b,s);
            continue;
        }
        double available=length-offset;
        /* Resolve a tie at an authored vertex using the observed length
         * refinement. The full chord bound can hide a real short join. */
        if(hi==1.0 && fabs(s->remain-available)<=s->endpoint_error) {
            s->remain=available;
            s->endpoint_error=0.0;
        }
        if(s->remain>available) {
            s->remain-=available;
            return hi==1.0 ? dash_piece(b,s,d,1.0,0) : QUANTAPDF_OK;
        }
        double next=s->remain==available ? length : offset+s->remain;
        double end=hi;
        if(!(next>offset)) return QUANTAPDF_ERROR_UNSUPPORTED;
        if(next<length) {
            double t=next/length;
            if(d->cubic) {
                status=dash_parameter(b,p,next,&t);
                if(status!=QUANTAPDF_OK) return status;
            }
            end=lo+(hi-lo)*t;
        }
        status=dash_piece(b,s,d,end,1);
        if(status!=QUANTAPDF_OK) return status;
        dash_next(b,s);
        offset=next;
    }
    return QUANTAPDF_OK;
}

/* User-space chord and control polygon bound arc length. Divide the
 * device-space error allowance across cubics and parameter intervals so
 * subdivision cannot accumulate a per-leaf phase drift. Validate the
 * tangent even in gaps, where the strip compiler never sees the curve. */
static quantapdf_status dash_cubic(stroke_builder *b,dash_cursor *s,dash_segment *d,
    const stroke_point *p,double lo,double hi,unsigned depth)
{
    stroke_point left[4],right[4];
    double mid=(lo+hi)*.5,gap,length=cubic_length(p,&gap);
    if(++b->dash_work>QP_DASH_WORK) return QUANTAPDF_ERROR_UNSUPPORTED;
    split_cubic(p,.5,left,right);
    if(same_point(left[2],right[1])) return QUANTAPDF_ERROR_UNSUPPORTED;
    if(length>0.0 && gap<=b->dash_error*(hi-lo)) {
        size_t i=0;
        double dx=p[3].x-p[0].x,dy=p[3].y-p[0].y;
        for(;i<3u;++i) {
            if(same_point(p[i],p[i+1u])) continue;
            if((p[i+1u].x-p[i].x)*dx+(p[i+1u].y-p[i].y)*dy<=0.0) break;
        }
        if(i==3u) {
            /* Both half estimates stay inside the certified bracket. Their
             * sum gives a second measurement for endpoint decisions. */
            double a=cubic_length(left,&gap),z=cubic_length(right,&gap);
            s->endpoint_error+=fabs((a+z)-length);
            quantapdf_status status=dash_leaf(b,s,d,left,lo,mid,a);
            if(status!=QUANTAPDF_OK) return status;
            return dash_leaf(b,s,d,right,mid,hi,z);
        }
    }
    if(depth>=QP_CURVE_DEPTH) return QUANTAPDF_ERROR_UNSUPPORTED;
    quantapdf_status status=dash_cubic(b,s,d,left,lo,mid,depth+1u);
    if(status!=QUANTAPDF_OK) return status;
    return dash_cubic(b,s,d,right,mid,hi,depth+1u);
}

typedef struct stroke_subpath {
    stroke_point start,current,first,last,pen_end;
    dash_cursor dash;
    size_t segments;
    int active,curves,had_line_command,open_terminal_return;
} stroke_subpath;

static int reversal(stroke_point u,stroke_point v)
{
    return u.x*v.y==u.y*v.x && u.x*v.x+u.y*v.y<=0.0;
}

static quantapdf_status stroke_segment(stroke_builder *b,stroke_subpath *s,
    const stroke_point *user,int cubic)
{
    const int dashed=b->source->dash_count!=0u;
    const stroke_point *p=user;
    stroke_point mapped[4],first,last;
    quantapdf_status status;
    /* Affine maps commute with de Casteljau splitting. Measure each dash in
     * user space, then cut its page-space hairline at the same parameter.
     * Compute tangents in the space where the pen is circular. */
    if(b->hairline_map) {
        const quantapdf_affine_transform *t=b->hairline_map;
        for(size_t i=0;i<4u;++i) {
            mapped[i]=(stroke_point){t->a*user[i].x+t->c*user[i].y,
                                    t->b*user[i].x+t->d*user[i].y};
            if(!valid_point(mapped[i])) return QUANTAPDF_ERROR_UNSUPPORTED;
        }
        p=mapped;
    }
    if(cubic) {
        if(!(direction(p[0],p[1],&first) || direction(p[0],p[2],&first) || direction(p[0],p[3],&first)) ||
           !(direction(p[2],p[3],&last) || direction(p[1],p[3],&last) || direction(p[0],p[3],&last)))
            return QUANTAPDF_ERROR_UNSUPPORTED;
    } else {
        if(!direction(p[0],p[3],&first)) return QUANTAPDF_ERROR_UNSUPPORTED;
        last=first;
    }
    if(!s->segments) {
        s->first=first;
        if(dashed) {
            status=dash_begin(b,&s->dash);
            if(status!=QUANTAPDF_OK) return status;
        }
    } else if(!dashed || s->dash.active) {
        status=join_directions(b,p[0],s->last,first);
        if(status!=QUANTAPDF_OK) return status;
    } else if(reversal(s->last,first)) {
        /* A gap cannot hide an unsupported cusp at an authored vertex. */
        return QUANTAPDF_ERROR_UNSUPPORTED;
    }
    if(dashed) {
        dash_segment d={{p[0],p[1],p[2],p[3]},first,last,0.0,cubic};
        status=cubic ? dash_cubic(b,&s->dash,&d,user,0.0,1.0,0u) :
            dash_leaf(b,&s->dash,&d,user,0.0,1.0,distance_between(user[0],user[3]));
    } else if(cubic) {
        status=cubic_strip(b,p,first,last,0u);
    } else {
        if(++b->curve_segments>QP_STROKE_POINTS) return QUANTAPDF_ERROR_UNSUPPORTED;
        status=segment(b,p[0],p[3],0,0);
    }
    if(status!=QUANTAPDF_OK) return status;
    s->current=user[3]; s->pen_end=p[3]; s->last=last;
    ++s->segments; s->curves|=cubic;
    return QUANTAPDF_OK;
}

static quantapdf_status stroke_line(stroke_builder *b,stroke_subpath *s,stroke_point z)
{
    stroke_point p[4]={s->current,s->current,z,z};
    if(same_point(s->current,z)) return QUANTAPDF_OK;
    return stroke_segment(b,s,p,0);
}
static quantapdf_status stroke_finish(stroke_builder *b,stroke_subpath *s,int closed)
{
    quantapdf_status status;
    if(!s->segments) {
        /* An open MOVE-only subpath is inert. CLOSE or a coincident
         * LINE makes it a zero-length stroke with the usual cap rules. */
        s->active=0;
        return closed || s->had_line_command ? zero_length_subpath(b,s->start) : QUANTAPDF_OK;
    }
    if(b->source->dash_count) {
        if(closed) {
            status=stroke_line(b,s,s->start);
            if(status!=QUANTAPDF_OK) return status;
            if(reversal(s->last,s->first)) return QUANTAPDF_ERROR_UNSUPPORTED;
        }
        /* A closed seam still terminates the last open dash fragment. */
        s->active=0;
        return s->dash.active ? dash_cap(b,s->pen_end,s->last,0) : QUANTAPDF_OK;
    }
    if(closed) {
        /* The same one-segment A→B→CLOSE rule applies when another
         * subpath makes the overall operation use the cubic compiler.
         * The first strip is already owned and validated by stroke_line.
         * A finite miter limit makes an exact reversal fall back to bevel. */
        if(!s->curves && s->segments==1u && !same_point(s->current,s->start)) {
            if(b->options->line_join==QUANTAPDF_COMPOSER_LINE_JOIN_ROUND) {
                status=round_cap(b,s->start,s->first,1);
                if(status!=QUANTAPDF_OK) return status;
                status=round_cap(b,s->current,s->first,0);
                if(status!=QUANTAPDF_OK) return status;
            }
            s->active=0; return QUANTAPDF_OK;
        }
        status=stroke_line(b,s,s->start); if(status!=QUANTAPDF_OK) return status;
        if(!s->curves && s->segments<3u) return QUANTAPDF_ERROR_UNSUPPORTED;
        status=join_directions(b,s->start,s->last,s->first);
    } else if(s->open_terminal_return) {
        /* Emit the coincident terminal/start cap at A exactly once.
         * B receives only its authored Bevel/Round join, never an
         * accidental line-cap extension. All geometry stays bounded. */
        status=dash_cap(b,s->start,s->first,1);
        if(status!=QUANTAPDF_OK) return status;
        status=b->options->line_join==QUANTAPDF_COMPOSER_LINE_JOIN_ROUND ?
            round_cap(b,s->current,s->last,0) : QUANTAPDF_OK;
    } else {
        status=dash_cap(b,s->start,s->first,1); if(status!=QUANTAPDF_OK) return status;
        status=dash_cap(b,s->current,s->last,0);
    }
    s->active=0; return status;
}
/* A monotone collinear cubic has exactly the length of its chord, even
 * with a nonlinear parameterization. Keep line dash positions exact. */
static int cubic_is_monotone_collinear(stroke_point p0,stroke_point p1,
    stroke_point p2,stroke_point p3)
{
    const double dx=p3.x-p0.x,dy=p3.y-p0.y;
    if(dx==0.0 && dy==0.0) return 0;
    if(dx*(p1.y-p0.y)-dy*(p1.x-p0.x)!=0.0 ||
        dx*(p2.y-p0.y)-dy*(p2.x-p0.x)!=0.0)
        return 0;
    if(fabs(dx)>=fabs(dy)) {
        return dx>0.0 ?
            p0.x<=p1.x && p1.x<=p2.x && p2.x<=p3.x :
            p0.x>=p1.x && p1.x>=p2.x && p2.x>=p3.x;
    }
    return dy>0.0 ?
        p0.y<=p1.y && p1.y<=p2.y && p2.y<=p3.y :
        p0.y>=p1.y && p1.y>=p2.y && p2.y>=p3.y;
}

static quantapdf_status stroke_path(stroke_builder *b)
{
    stroke_subpath s={0};
    for(size_t i=0;i<b->source->command_count;++i) {
        const quantapdf_composer_path_command *c=&b->source->commands[i];
        stroke_point p={0,0};
        quantapdf_status status;
        if(c->kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO ||
           c->kind==QUANTAPDF_COMPOSER_PATH_LINE_TO ||
           c->kind==QUANTAPDF_COMPOSER_PATH_CUBIC_TO)
            p=(stroke_point){(double)c->point1.x,(double)c->point1.y};
        if(c->kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO) {
            if(s.active) { status=stroke_finish(b,&s,0); if(status!=QUANTAPDF_OK) return status; }
            if(!valid_point(p)) return QUANTAPDF_ERROR_UNSUPPORTED;
            memset(&s,0,sizeof(s)); s.active=1; s.start=s.current=p;
        } else if(c->kind==QUANTAPDF_COMPOSER_PATH_LINE_TO) {
            if(!s.active || !valid_point(p)) return QUANTAPDF_ERROR_UNSUPPORTED;
            s.had_line_command=1;
            /* An exact terminal A→B→A solid return reuses the first strip.
             * CLOSE supplies its own reversal join. An open return receives
             * the shared cap at A only once. */
            if(!b->source->dash_count && s.segments==1u && !s.curves &&
               same_point(p,s.start) && !same_point(s.current,s.start)) {
                if(i+1u==b->source->command_count ||
                   b->source->commands[i+1u].kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO) {
                    s.open_terminal_return=1;
                    continue;
                }
                if(b->source->commands[i+1u].kind==QUANTAPDF_COMPOSER_PATH_CLOSE) continue;
            }
            status=stroke_line(b,&s,p); if(status!=QUANTAPDF_OK) return status;
        } else if(c->kind==QUANTAPDF_COMPOSER_PATH_CUBIC_TO) {
            stroke_point controls[4]={s.current,p,{c->point2.x,c->point2.y},{c->point3.x,c->point3.y}};
            if(!s.active || !valid_point(p) || !valid_point(controls[2]) || !valid_point(controls[3])) return QUANTAPDF_ERROR_UNSUPPORTED;
            if(b->source->dash_count && cubic_is_monotone_collinear(controls[0],p,controls[2],controls[3])) {
                status=stroke_line(b,&s,controls[3]);
                if(status!=QUANTAPDF_OK) return status;
                continue;
            }
            status=stroke_segment(b,&s,controls,1);
            if(status!=QUANTAPDF_OK) return status;
        } else if(c->kind==QUANTAPDF_COMPOSER_PATH_CLOSE) {
            if(!s.active) return QUANTAPDF_ERROR_UNSUPPORTED;
            status=stroke_finish(b,&s,1); if(status!=QUANTAPDF_OK) return status;
        } else return QUANTAPDF_ERROR_UNSUPPORTED;
    }
    return s.active ? stroke_finish(b,&s,0) : QUANTAPDF_OK;
}

void quantapdf_ir_stroke_polyline_dispose_v1(quantapdf_composer_path_operation *fill)
{
    if (!fill) return;
    free(fill->commands); memset(fill,0,sizeof(*fill));
}

/* FIT has a minimum width of 2 / (|M ex| + |M ey|). Physical hairlines
 * use the isotropic page-to-device scale, so this gives one pixel. */
static quantapdf_status plan_stroke_width(
    quantapdf_composer_path_options *o,const double *device)
{
    double a=1.0,b=0.0,c=0.0,d=1.0;
    {
        const quantapdf_affine_transform *t=&o->transform;
        if (!default_transform(t)) {
            a=t->a; b=t->b; c=t->c; d=t->d;
        }
    }
    const double xa=a*device[0]+b*device[2];
    const double xb=a*device[1]+b*device[3];
    const double ya=c*device[0]+d*device[2];
    const double yb=c*device[1]+d*device[3];
    const double x_unit=hypot(xa,xb), y_unit=hypot(ya,yb);
    const double sum=x_unit+y_unit;
    if (!isfinite(x_unit) || !isfinite(y_unit) || !isfinite(sum) ||
        sum <= 0.0 || !isfinite(xa*yb-xb*ya) ||
        xa*yb-xb*ya == 0.0)
        return QUANTAPDF_ERROR_UNSUPPORTED;
    const double width=fmax((double)o->stroke_width,2.0/sum);
    if (!isfinite(width) || width <= 0.0 || width > 2048.0)
        return QUANTAPDF_ERROR_UNSUPPORTED;
    o->stroke_width=(float)width;
    if (!isfinite(o->stroke_width) ||
        o->stroke_width <= 0.0f ||
        o->stroke_width > 2048.0f)
        return QUANTAPDF_ERROR_UNSUPPORTED;
    return QUANTAPDF_OK;
}

static quantapdf_status outline_impl(
    const quantapdf_composer_path_operation *source,size_t max_edges,const double *device,
    quantapdf_composer_path_command *scratch,quantapdf_composer_path_operation *out_fill)
{
    stroke_builder b={0};
    stroke_point points[QP_STROKE_POINTS];
    size_t n=0;
    int zero_length_segment=0;
    double shortest_dash=QP_STROKE_COORD,dash_scale=0.0;
    quantapdf_status status=QUANTAPDF_ERROR_UNSUPPORTED;
    const quantapdf_composer_path_options *o;
    quantapdf_composer_path_options effective_options={0};
    if (!out_fill) return QUANTAPDF_ERROR_ARGUMENT;
    memset(out_fill,0,sizeof(*out_fill));
    if (!source || max_edges==0u) return QUANTAPDF_ERROR_ARGUMENT;
    o=&source->options;
    if (!source->commands || source->command_count==0u ||
        (source->command_count==1u &&
         source->commands[0].kind!=QUANTAPDF_COMPOSER_PATH_MOVE_TO) ||
        source->command_count>QP_STROKE_POINTS ||
        o->stroke!=1 || o->fill!=0 || (o->stroke_argb>>24)!=255u ||
        !isfinite(o->stroke_width) || o->stroke_width<0 || o->stroke_width>2048 ||
        (o->stroke_width==0 && !scratch) ||
        !isfinite(o->miter_limit) || o->miter_limit<1 || o->miter_limit>1000 ||
        (o->line_cap!=QUANTAPDF_COMPOSER_LINE_CAP_BUTT &&
         o->line_cap!=QUANTAPDF_COMPOSER_LINE_CAP_SQUARE &&
         o->line_cap!=QUANTAPDF_COMPOSER_LINE_CAP_ROUND) ||
        (o->line_join!=QUANTAPDF_COMPOSER_LINE_JOIN_MITER &&
         o->line_join!=QUANTAPDF_COMPOSER_LINE_JOIN_BEVEL &&
         o->line_join!=QUANTAPDF_COMPOSER_LINE_JOIN_ROUND) ||
        source->dash_count>QP_DASH_ITEMS || !isfinite(source->dash_phase) ||
        source->dash_phase<0 || source->dash_phase>1000000000.0f ||
        (source->dash_count==0u && source->dash_phase!=0) ||
        (source->dash_count!=0u && source->dash_lengths==NULL) ||
        o->graphics_state_id!=0 ||
        o->fill_paint_id!=0 || o->stroke_paint_id!=0)
        return QUANTAPDF_ERROR_UNSUPPORTED;
    effective_options=*o;
    if(scratch && o->stroke_width==0 && source->dash_count && !default_transform(&o->transform)) {
        dash_scale=arc_scale(o,device);
        if(dash_scale<=0.0) return QUANTAPDF_ERROR_UNSUPPORTED;
        b.hairline_map=&o->transform;
        /* Keep the local origin separate to preserve float precision. */
        effective_options.transform=(quantapdf_affine_transform){1,0,0,1,o->transform.e,o->transform.f};
    }
    /* Physical PDFs retain subpixel widths. Only a zero-width hairline
     * requests the thinnest device stroke. FIT retains its own minimum. */
    if (device != NULL && (!scratch || o->stroke_width==0)) {
        status=plan_stroke_width(&effective_options,device);
        if (status!=QUANTAPDF_OK) return status;
    }
    for(size_t i=0;i<source->command_count;++i)
        if(source->commands[i].kind==QUANTAPDF_COMPOSER_PATH_CUBIC_TO) ++b.curve_count;
    if(b.curve_count || o->line_cap==QUANTAPDF_COMPOSER_LINE_CAP_ROUND ||
        o->line_join==QUANTAPDF_COMPOSER_LINE_JOIN_ROUND) {
        b.arc_scale=arc_scale(&effective_options,device);
        if(b.arc_scale<=0.0) return QUANTAPDF_ERROR_UNSUPPORTED;
        if(!b.hairline_map) dash_scale=b.arc_scale;
    }
    for(size_t i=0;i<source->dash_count;++i) {
        double v=source->dash_lengths[i];
        if(!isfinite(v) || v<0.0 || v>QP_STROKE_COORD) return QUANTAPDF_ERROR_UNSUPPORTED;
        b.dash_period+=v;
        if(v>0.0 && v<shortest_dash) shortest_dash=v;
    }
    if(source->dash_count && b.dash_period==0.0) return QUANTAPDF_ERROR_UNSUPPORTED;
    if(source->dash_count%2u) b.dash_period*=2.0;
    b.source=source;
    b.commands=scratch?scratch:calloc(QP_STROKE_COMMANDS,sizeof(*b.commands));
    if (!b.commands) return QUANTAPDF_ERROR_NOMEM;
    b.max_edges=max_edges; b.options=&effective_options;
    if(b.curve_count && source->dash_count)
        b.dash_error=fmin(QP_DASH_LENGTH_ERROR/dash_scale,
            shortest_dash*QP_DASH_RELATIVE_ERROR)/b.curve_count;
    if(b.curve_count || source->dash_count) {
        status=stroke_path(&b); if(status!=QUANTAPDF_OK) goto fail;
        goto publish;
    }
    for (size_t i=0;i<source->command_count;++i) {
        const quantapdf_composer_path_command *c=&source->commands[i];
        stroke_point p={0,0};
        if(c->kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO || c->kind==QUANTAPDF_COMPOSER_PATH_LINE_TO)
            p=(stroke_point){(double)c->point1.x,(double)c->point1.y};
        if (c->kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO) {
            if (n) {
                /* An unpainted MOVE is valid, including before another
                 * subpath; a repeated LINE_TO uses the degenerate cap path. */
                if(n>1u || zero_length_segment) {
                    status=n==1u ? zero_length_subpath(&b,points[0]) :
                        subpath(&b,points,n,0);
                    if(status!=QUANTAPDF_OK) goto fail;
                }
            }
            if (!valid_point(p)) goto fail;
            n=1u; points[0]=p; zero_length_segment=0;
        } else if (c->kind==QUANTAPDF_COMPOSER_PATH_LINE_TO) {
            if (!n || !valid_point(p)) goto fail;
            if (!same_point(points[n-1u],p)) points[n++]=p;
            else zero_length_segment=1;
        } else if (c->kind==QUANTAPDF_COMPOSER_PATH_CLOSE) {
            status=subpath(&b,points,n,1); if(status!=QUANTAPDF_OK) goto fail;
            n=0; zero_length_segment=0;
        } else goto fail;
    }
    if(n) {
        if(n>1u || zero_length_segment) {
            status=n==1u ? zero_length_subpath(&b,points[0]) :
                subpath(&b,points,n,0);
            if(status!=QUANTAPDF_OK) goto fail;
        }
    }
publish:
    if (b.count==0) {
        /* A validated path entirely inside an off interval has exactly empty
         * coverage. Opposite directed edges encode that zero-winding fill,
         * while still passing normal transform/Clip/budget validation. */
        effective_options.transform=o->transform;
        b.commands[0]=source->commands[0];
        int found_distinct=0;
        for(size_t i=1;i<source->command_count;++i) {
            if(source->commands[i].kind==QUANTAPDF_COMPOSER_PATH_LINE_TO &&
                (source->commands[i].point1.x!=b.commands[0].point1.x ||
                 source->commands[i].point1.y!=b.commands[0].point1.y)) {
                b.commands[1]=source->commands[i];
                found_distinct=1;
                break;
            }
        }
        if(!found_distinct) {
            const quantapdf_point at=b.commands[0].point1;
            b.commands[1].kind=QUANTAPDF_COMPOSER_PATH_LINE_TO;
            b.commands[1].point1=(quantapdf_point){
                at.x<=QP_STROKE_COORD-1.0f ? at.x+1.0f : at.x-1.0f,at.y};
        }
        if(b.commands[1].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO || max_edges<2u) goto fail;
        b.commands[2].kind=QUANTAPDF_COMPOSER_PATH_CLOSE; b.count=3u;
    }
    out_fill->commands=b.commands; out_fill->command_count=b.count;
    out_fill->options.fill=1; out_fill->options.fill_argb=o->stroke_argb;
    out_fill->options.fill_rule=QUANTAPDF_COMPOSER_FILL_NONZERO;
    out_fill->options.transform=effective_options.transform;
    return QUANTAPDF_OK;
fail:
    if(!scratch) free(b.commands);
    return status==QUANTAPDF_OK ? QUANTAPDF_ERROR_UNSUPPORTED : status;
}

quantapdf_status quantapdf_ir_stroke_polyline_outline_v1(
    const quantapdf_composer_path_operation *source,size_t max_edges,
    quantapdf_composer_path_operation *out_fill)
{
    return outline_impl(source,max_edges,NULL,NULL,out_fill);
}
quantapdf_status quantapdf_ir_stroke_polyline_outline_v1_planned(
    const quantapdf_composer_path_operation *source,size_t max_edges,
    const quantapdf_native_device_plan *plan,quantapdf_composer_path_operation *out_fill)
{
    if(!out_fill) return QUANTAPDF_ERROR_ARGUMENT;
    memset(out_fill,0,sizeof(*out_fill));
    if(!plan) return QUANTAPDF_ERROR_ARGUMENT;
    if(!quantapdf_native_device_plan_matches_page(plan,(float)plan->width_points,
        (float)plan->height_points,QUANTAPDF_NATIVE_DEVICE_MAX_PIXELS)) return QUANTAPDF_ERROR_UNSUPPORTED;
    return outline_impl(source,max_edges,plan->from_composer,NULL,out_fill);
}

size_t quantapdf_ir_stroke_scratch_bytes_v1(void)
{
    return QP_STROKE_COMMANDS*sizeof(quantapdf_composer_path_command);
}

quantapdf_status quantapdf_ir_stroke_scene_v1(
    const quantapdf_composer_path_operation *source,size_t max_edges,
    const double device[6],quantapdf_composer_path_command *scratch,
    quantapdf_composer_path_operation *out_fill)
{
    return outline_impl(source,max_edges,device,scratch,out_fill);
}

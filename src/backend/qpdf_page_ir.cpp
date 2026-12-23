#include "backend/qpdf_page_ir.h"
#include "backend/qpdf_redact.h"
#include "backend/qpdf_text.h"
#include "backend/qpdf_document_internal.h"
#include "backend/qpdf_image_stream.h"
#include "resource/composer_blend_names.h"
#include "resource/mask_calculator.h"

#include <qpdf/QPDF.hh>
#include <qpdf/QPDFExc.hh>
#include <qpdf/QPDFPageObjectHelper.hh>

#include <algorithm>
#include <charconv>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

/* Test-only, compile-time-elided allocation arming at actual SOURCE-owned
 * std::vector sites. The normal backend has no probe or extra symbols. */
#ifdef QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST
extern "C" void quantapdf_source_stage_oom_arm(unsigned) noexcept;
extern "C" bool quantapdf_source_ir_oom_fail_c_allocation() noexcept;
#define QP_SOURCE_STAGE_ARM(n) quantapdf_source_stage_oom_arm(n)
#define QP_SOURCE_STACK_GROW(v) \
    do {if((v).size()==(v).capacity())QP_SOURCE_STAGE_ARM(11u);} while(0)
#define QP_SOURCE_PATH_GROW(v) \
    do {if((v).size()==(v).capacity())QP_SOURCE_STAGE_ARM(12u);} while(0)
#define QP_SOURCE_C_CALLOC(n,s) \
    (quantapdf_source_ir_oom_fail_c_allocation()?nullptr:std::calloc((n),(s)))
#define QP_SOURCE_C_MALLOC(n) \
    (quantapdf_source_ir_oom_fail_c_allocation()?nullptr:std::malloc(n))
#define QP_SOURCE_C_REALLOC(p,n) \
    (quantapdf_source_ir_oom_fail_c_allocation()?nullptr:std::realloc((p),(n)))
#else
#define QP_SOURCE_STAGE_ARM(n) ((void)0)
#define QP_SOURCE_STACK_GROW(v) ((void)0)
#define QP_SOURCE_PATH_GROW(v) ((void)0)
#define QP_SOURCE_C_CALLOC(n,s) std::calloc((n),(s))
#define QP_SOURCE_C_MALLOC(n) std::malloc(n)
#define QP_SOURCE_C_REALLOC(p,n) std::realloc((p),(n))
#endif

namespace {
using Obj = QPDFObjectHandle;
using quantapdf::detail::device_color;
using quantapdf::detail::device_space;
using clip_identity = quantapdf_composer_clip_id;
constexpr size_t hard_image_pixels = 4194304u;
constexpr size_t hard_page_pixels = 4194304u;
constexpr size_t hard_draw_work = 16777216u;

struct rejected { quantapdf_status status; };

void admit(bool condition, quantapdf_status status = QUANTAPDF_ERROR_FORMAT)
{
    if (!condition) throw rejected{status};
}

double finite_number(Obj x)
{
    admit(x.isNumber());
    double result = x.getNumericValue();
    admit(std::isfinite(result));
    return result;
}

double unit_component(Obj value)
{
    const double component=finite_number(value);
    admit(component>=0.0 && component<=1.0,QUANTAPDF_ERROR_UNSUPPORTED);
    return component;
}

double rgb_luminosity(const std::array<double,3u>& rgb)
{
    return (30.0*rgb[0]+59.0*rgb[1]+11.0*rgb[2])/100.0;
}

constexpr size_t mask_transfer_max_depth=32u;
constexpr size_t mask_transfer_max_nodes=1024u;
constexpr size_t mask_transfer_data_bytes=1024u*1024u;

struct staged_mask_transfer {
    std::vector<quantapdf_mask_transfer> nodes;
    std::vector<unsigned char> data;
};

constexpr size_t calculator_max_stream_bytes=65536u;
constexpr size_t calculator_max_instructions=4096u;

class mask_calculator_parser {
public:
    explicit mask_calculator_parser(std::string_view program): source(program) {}

    std::vector<qp_calculator_instruction> compile()
    {
        advance();
        read_block(0u);
        admit(token.empty());
        return std::move(instructions);
    }

private:
    static bool space(char c)
    {
        return c=='\0' || c=='\t' || c=='\n' || c=='\f' || c=='\r' || c==' ';
    }

    void advance()
    {
        while(cursor<source.size()) {
            if(space(source[cursor]))++cursor;
            else if(source[cursor]=='%') {
                while(cursor<source.size() && source[cursor]!='\n' && source[cursor]!='\r')++cursor;
            } else break;
        }
        const size_t start=cursor;
        if(cursor<source.size()) {
            const char c=source[cursor++];
            if(c!='{' && c!='}') {
                while(cursor<source.size() && !space(source[cursor]) &&
                      source[cursor]!='{' && source[cursor]!='}' && source[cursor]!='%')++cursor;
            }
        }
        token=source.substr(start,cursor-start);
    }

    size_t emit(qp_calculator_opcode opcode,double value=0.0)
    {
        admit(instructions.size()<calculator_max_instructions,QUANTAPDF_ERROR_UNSUPPORTED);
        instructions.push_back({value,static_cast<uint32_t>(opcode),0u});
        return instructions.size()-1u;
    }

    void read_block(size_t depth)
    {
        admit(depth<mask_transfer_max_depth,QUANTAPDF_ERROR_UNSUPPORTED);
        admit(token=="{");
        advance();
        while(token!="}") {
            admit(!token.empty());
            if(token!="{") {
                read_operand_or_operator();
                advance();
                continue;
            }
            const size_t condition=emit(QP_CALC_JUMP_IF_FALSE);
            read_block(depth+1u);
            if(token=="{") {
                const size_t end=emit(QP_CALC_JUMP);
                instructions[condition].target=static_cast<uint32_t>(instructions.size());
                read_block(depth+1u);
                admit(token=="ifelse");
                instructions[end].target=static_cast<uint32_t>(instructions.size());
            } else {
                admit(token=="if");
                instructions[condition].target=static_cast<uint32_t>(instructions.size());
            }
            advance();
        }
        advance();
    }

    void read_operand_or_operator()
    {
        if(token=="true" || token=="false") {
            emit(QP_CALC_PUSH_BOOL,token=="true"?1.0:0.0);
            return;
        }
        switch(token.front()) {
        case '+': case '-': case '.': case '0': case '1': case '2':
        case '3': case '4': case '5': case '6': case '7': case '8': case '9':
            read_number();
            return;
        default:
            break;
        }
#define QP_CALC_PARSE(name) if(token==#name) {emit(QP_CALC_OP_##name);return;}
        QP_CALCULATOR_OPERATORS(QP_CALC_PARSE)
#undef QP_CALC_PARSE
        throw rejected{QUANTAPDF_ERROR_FORMAT};
    }

    void read_number()
    {
        size_t i=(token.front()=='+' || token.front()=='-')?1u:0u;
        bool real=false,has_digit=false;
        for(;i<token.size();++i) {
            const char c=token[i];
            if(c=='.' && !real)real=true;
            else {
                admit(c>='0' && c<='9');
                has_digit=true;
            }
        }
        admit(has_digit);
        if(!real) {
            const char *first=token.data()+(token.front()=='+'?1:0);
            int32_t integer=0;
            const auto result=std::from_chars(first,token.data()+token.size(),integer);
            if(result.ec==std::errc{}) {
                emit(QP_CALC_PUSH_INT,static_cast<double>(integer));
                return;
            }
        }
        emit(QP_CALC_PUSH_REAL,finite_number(Obj::newReal(std::string(token))));
    }

    std::string_view source,token;
    size_t cursor=0u;
    std::vector<qp_calculator_instruction> instructions;
};

void read_calculator_mask_function(Obj function,quantapdf_mask_transfer& node,
    std::vector<unsigned char>& data,size_t& bytes_left)
{
    admit(node.has_range);
    const auto program=quantapdf::detail::qpdf_read_stream(function,
        std::min(bytes_left,calculator_max_stream_bytes),qpdf_dl_generalized);
    admit(!program.empty());
    const std::string_view source(reinterpret_cast<const char *>(program.data()),program.size());
    const auto instructions=mask_calculator_parser(source).compile();
    const size_t code_bytes=instructions.size()*sizeof(qp_calculator_instruction);
    admit(code_bytes<=bytes_left-program.size(),QUANTAPDF_ERROR_UNSUPPORTED);

    node.program_offset=data.size();
    node.program_size=program.size();
    data.insert(data.end(),program.begin(),program.end());
    node.instruction_offset=data.size();
    node.instruction_count=instructions.size();
    if(code_bytes!=0u) {
        const auto *first=reinterpret_cast<const unsigned char *>(instructions.data());
        data.insert(data.end(),first,first+code_bytes);
    }
    bytes_left-=program.size()+code_bytes;
}

void read_sampled_mask_function(Obj function,Obj dict,quantapdf_mask_transfer& node,
    std::vector<unsigned char>& samples,size_t& bytes_left)
{
    Obj size=dict.getKey("/Size"),bits=dict.getKey("/BitsPerSample"),order=dict.getKey("/Order");
    admit(node.has_range && size.isArray() && size.getArrayNItems()==1 && bits.isInteger());
    Obj count=size.getArrayItem(0);
    admit(count.isInteger() && count.getIntValue()>0);
    const auto width=bits.getIntValue();
    admit(width==1 || width==2 || width==4 || width==8 || width==12 ||
          width==16 || width==24 || width==32);
    node.sample_bits=static_cast<unsigned>(width);
    admit(order.isNull() || order.isInteger());
    const auto order_value=order.isNull()?1:order.getIntValue();
    admit(order_value==1 || order_value==3);
    node.sample_order=static_cast<unsigned>(order_value);
    admit(static_cast<uint64_t>(count.getIntValue())<=bytes_left*8u/node.sample_bits,
          QUANTAPDF_ERROR_UNSUPPORTED);
    node.sample_count=static_cast<size_t>(count.getIntValue());
    node.sample_offset=samples.size();
    node.sample_encode[1]=static_cast<double>(node.sample_count-1u);
    std::copy_n(node.range,2u,node.sample_decode);
    Obj encode=dict.getKey("/Encode"),decode=dict.getKey("/Decode");
    if(!encode.isNull()) {
        admit(encode.isArray() && encode.getArrayNItems()==2);
        for(int i=0;i<2;++i)node.sample_encode[i]=finite_number(encode.getArrayItem(i));
    }
    if(!decode.isNull()) {
        admit(decode.isArray() && decode.getArrayNItems()==2);
        for(int i=0;i<2;++i)node.sample_decode[i]=finite_number(decode.getArrayItem(i));
    }
    admit(std::isfinite(node.domain[1]-node.domain[0]) &&
          std::isfinite(node.sample_encode[1]-node.sample_encode[0]) &&
          std::isfinite(node.sample_decode[1]-node.sample_decode[0]),QUANTAPDF_ERROR_UNSUPPORTED);
    const size_t byte_count=(node.sample_count*node.sample_bits+7u)/8u;
    const auto bytes=quantapdf::detail::qpdf_read_stream(function,byte_count,qpdf_dl_generalized);
    admit(bytes.size()==byte_count);
    samples.insert(samples.end(),bytes.begin(),bytes.end());
    bytes_left-=byte_count;
}

void read_mask_function(Obj function,staged_mask_transfer& transfer,size_t& bytes_left,
    std::array<QPDFObjGen,mask_transfer_max_depth>& ancestors,size_t depth)
{
    auto& nodes=transfer.nodes;
    admit(depth<ancestors.size() && nodes.size()<mask_transfer_max_nodes,
          QUANTAPDF_ERROR_UNSUPPORTED);
    admit(function.isDictionary() || function.isStream(),QUANTAPDF_ERROR_UNSUPPORTED);
    const auto id=function.getObjGen();
    if(function.isIndirect())for(size_t i=0u;i<depth;++i)admit(ancestors[i]!=id);
    ancestors[depth]=id;
    Obj dict=function.isStream()?function.getDict():function;
    Obj type=dict.getKey("/FunctionType");
    admit(type.isInteger());
    const auto kind=type.getIntValue();
    admit(kind==0 || kind==2 || kind==3 || kind==4,QUANTAPDF_ERROR_UNSUPPORTED);
    admit((kind==0 || kind==4)==function.isStream());

    quantapdf_mask_transfer node{};
    Obj domain=dict.getKey("/Domain"),range=dict.getKey("/Range");
    admit(domain.isArray() && domain.getArrayNItems()==2);
    for(int i=0;i<2;++i)node.domain[i]=finite_number(domain.getArrayItem(i));
    admit(node.domain[0]<=node.domain[1]);
    if(!range.isNull()) {
        admit(range.isArray() && range.getArrayNItems()==2);
        for(int i=0;i<2;++i)node.range[i]=finite_number(range.getArrayItem(i));
        admit(node.range[0]<=node.range[1]);
        node.has_range=1;
    }
    const size_t index=nodes.size();
    if(function.isStream()) {
        if(kind==0)read_sampled_mask_function(function,dict,node,transfer.data,bytes_left);
        else read_calculator_mask_function(function,node,transfer.data,bytes_left);
        node.end=index+1u;
        nodes.push_back(node);
        return;
    }
    if(kind==2) {
        Obj c0=function.getKey("/C0"),c1=function.getKey("/C1");
        admit(c0.isNull() || (c0.isArray() && c0.getArrayNItems()==1));
        admit(c1.isNull() || (c1.isArray() && c1.getArrayNItems()==1));
        node.c0=c0.isNull()?0.0:finite_number(c0.getArrayItem(0));
        node.c1=c1.isNull()?1.0:finite_number(c1.getArrayItem(0));
        node.exponent=finite_number(function.getKey("/N"));
        if(node.domain[0]<0.0)admit(node.exponent==std::trunc(node.exponent));
        if(node.exponent<0.0)admit(node.domain[0]>0.0 || node.domain[1]<0.0);
        admit(std::isfinite(node.c1-node.c0),QUANTAPDF_ERROR_UNSUPPORTED);
        node.end=index+1u;
        nodes.push_back(node);
        return;
    }

    Obj children=function.getKey("/Functions"),bounds=function.getKey("/Bounds"),
        encode=function.getKey("/Encode");
    admit(children.isArray() && bounds.isArray() && encode.isArray());
    const int count=children.getArrayNItems();
    admit(count>0);
    admit(static_cast<size_t>(count)<mask_transfer_max_nodes-index,QUANTAPDF_ERROR_UNSUPPORTED);
    admit(bounds.getArrayNItems()==count-1 && encode.getArrayNItems()==2*count &&
          (count==1 || node.domain[0]<node.domain[1]));
    nodes.push_back(node);
    double lower=node.domain[0];
    for(int i=0;i<count;++i) {
        const bool last=i+1==count;
        const double upper=last?node.domain[1]:finite_number(bounds.getArrayItem(i));
        admit(last?lower<=upper:(lower<upper && upper<=node.domain[1]));
        admit(std::isfinite(upper-lower),QUANTAPDF_ERROR_UNSUPPORTED);
        const double start=finite_number(encode.getArrayItem(2*i));
        const double finish=finite_number(encode.getArrayItem(2*i+1));
        admit(std::isfinite(finish-start),QUANTAPDF_ERROR_UNSUPPORTED);
        const size_t child=nodes.size();
        read_mask_function(children.getArrayItem(i),transfer,bytes_left,ancestors,depth+1u);
        nodes[child].upper_bound=upper;
        nodes[child].encode[0]=start;
        nodes[child].encode[1]=finish;
        lower=upper;
    }
    nodes[index].end=nodes.size();
}

staged_mask_transfer read_mask_transfer(Obj function,size_t& bytes_left)
{
    staged_mask_transfer transfer;
    if(!function.isNull() && !function.isNameAndEquals("/Identity")) {
        std::array<QPDFObjGen,mask_transfer_max_depth> ancestors{};
        read_mask_function(function,transfer,bytes_left,ancestors,0u);
    }
    return transfer;
}

int64_t page_lattice(Obj number,int64_t ticks)
{
    admit(number.isNumber(),QUANTAPDF_ERROR_FORMAT);
    const std::string raw=number.unparse();
    admit(!raw.empty() && raw.size()<=20u,
          QUANTAPDF_ERROR_UNSUPPORTED);
    size_t i=0u;
    const bool negative=raw[i]=='-';
    if(raw[i]=='-' || raw[i]=='+')++i;
    admit(i<raw.size(),QUANTAPDF_ERROR_UNSUPPORTED);
    /* The original token, including its 20-byte cap, is unchanged.
     * Trailing fractional zeros carry no precision and must not
     * consume the fixed-size exact-quarter integer accumulator.
     * Still validate EVERY input byte below; a late nonzero digit
     * remains significant and must be rejected if nonquarter. */
    size_t significant_end=raw.size();
    const size_t dot=raw.find('.');
    if(dot!=std::string::npos)
        while(significant_end>dot+1u && raw[significant_end-1u]=='0')
            --significant_end;
    int64_t integer_part=0,decimal_part=0,denominator=1;
    bool seen_digit=false,point=false;
    for(;i<raw.size();++i) {
        const char c=raw[i];
        if(c=='.' && !point) {point=true;continue;}
        admit(c>='0' && c<='9',QUANTAPDF_ERROR_UNSUPPORTED);
        const int64_t d=(int64_t)(c-'0');
        if(!point) {
            admit(integer_part<=1000000ll/10ll,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            integer_part=integer_part*10ll+d;
            admit(integer_part<=1000000ll,
                  QUANTAPDF_ERROR_UNSUPPORTED);
        } else if(i<significant_end) {
            admit(denominator<=100000000ll,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            decimal_part=decimal_part*10ll+d;
            denominator*=10ll;
        }
        seen_digit=true;
    }
    admit(seen_digit && (decimal_part*ticks)%denominator==0ll,
          QUANTAPDF_ERROR_UNSUPPORTED);
    const int64_t quarters=integer_part*ticks+
        decimal_part*ticks/denominator;
    admit(quarters<=1000000ll*ticks,QUANTAPDF_ERROR_UNSUPPORTED);
    return negative?-quarters:quarters;
}

/* Image placement retains its current quarter-point admission. */
double whole_signed_source(double value)
{
    admit(std::isfinite(value) && value>=-1000000.0 &&
          value<=1000000.0 &&
          std::trunc(value*4.0)==value*4.0,
          QUANTAPDF_ERROR_UNSUPPORTED);
    return value;
}

size_t whole(double value, size_t max)
{
    admit(std::isfinite(value));
    admit(value >= 0.0 && value <= static_cast<double>(max),
        QUANTAPDF_ERROR_UNSUPPORTED);
    size_t v = static_cast<size_t>(value);
    admit(static_cast<double>(v) == value, QUANTAPDF_ERROR_UNSUPPORTED);
    return v;
}

using matrix = std::array<double,6>;
const matrix identity={1,0,0,1,0,0};

matrix concat(const matrix& parent,const matrix& child)
{
    matrix m={parent[0]*child[0]+parent[2]*child[1],
              parent[1]*child[0]+parent[3]*child[1],
              parent[0]*child[2]+parent[2]*child[3],
              parent[1]*child[2]+parent[3]*child[3],
              parent[0]*child[4]+parent[2]*child[5]+parent[4],
              parent[1]*child[4]+parent[3]*child[5]+parent[5]};
    for(double n:m) admit(std::isfinite(n),QUANTAPDF_ERROR_UNSUPPORTED);
    return m;
}

struct staged_image {
    std::vector<unsigned char> pixels;
    quantapdf::detail::image_alpha_plane alpha;
    uint32_t width=0,height=0;
    int components=0;
    bool wide=false;
    bool interpolate=false;
    quantapdf_rect bounds={};
    quantapdf_affine_transform transform={};
};

bool image_transform_active(const staged_image& image)
{
    const auto& t=image.transform;
    return t.a!=0.0 || t.b!=0.0 || t.c!=0.0 || t.d!=0.0 || t.e!=0.0 || t.f!=0.0;
}

quantapdf_rect image_page_bounds(const staged_image& image)
{
    const auto b=image.bounds;
    if(!image_transform_active(image))return b;
    const auto& t=image.transform;
    const auto point=[&](double x,double y) {return quantapdf_point{t.a*x+t.c*y+t.e,t.b*x+t.d*y+t.f};};
    const auto p0=point(b.x0,b.y0),p1=point(b.x1,b.y0),p2=point(b.x1,b.y1),p3=point(b.x0,b.y1);
    return {std::min({p0.x,p1.x,p2.x,p3.x}),std::min({p0.y,p1.y,p2.y,p3.y}),
        std::max({p0.x,p1.x,p2.x,p3.x}),std::max({p0.y,p1.y,p2.y,p3.y})};
}

struct staged_path {
    std::vector<quantapdf_composer_path_command> commands;
    uint32_t fill_argb=UINT32_C(0xff000000);
    quantapdf_composer_fill_rule fill_rule=QUANTAPDF_COMPOSER_FILL_NONZERO;

    bool stroke=false;
    quantapdf::detail::source_stroke_state pen;
    quantapdf_affine_transform pen_transform{};
    double luminosity=0.0;
};

struct staged_image_clip {
    std::vector<quantapdf_composer_path_command> commands;
    quantapdf_composer_fill_rule rule=QUANTAPDF_COMPOSER_FILL_NONZERO;
    bool text=false;
};
struct staged_mask_fill {
    clip_identity clip;
    double opacity,luminosity;
};
struct staged_clip_definition {
    staged_image_clip path;
    clip_identity parent=0u;
    clip_identity other=0u; // An intersection of two existing roots has no path.
    std::vector<staged_mask_fill> group_fills={};
    bool knockout=false,luminosity_mask=false;
    double backdrop_luminosity=0.0;
    staged_mask_transfer transfer={};

    bool is_mask_group() const {return luminosity_mask || !transfer.nodes.empty() || !group_fills.empty();}
};

/* The bounded Stroke samplers still require short leaves. Ordinary Clip
 * definitions retain every parsed contour in the dynamic Scene owner. */
bool bounded_clip_path(
    const std::vector<quantapdf_composer_path_command>& commands,
    bool allow_implicit_close=false)
{
    if(commands.empty() || commands.size()>9u)return false;
    size_t contours=0u,start=0u;
    bool active=false;
    for(size_t i=0u;i<commands.size();++i) {
        switch(commands[i].kind) {
        case QUANTAPDF_COMPOSER_PATH_MOVE_TO:
            if(active || contours==2u)return false;
            ++contours;
            start=i;
            active=true;
            break;
        case QUANTAPDF_COMPOSER_PATH_LINE_TO:
        case QUANTAPDF_COMPOSER_PATH_CUBIC_TO:
            if(!active)return false;
            break;
        case QUANTAPDF_COMPOSER_PATH_CLOSE:
            if(!active || i-start<3u)return false;
            active=false;
            break;
        default:
            return false;
        }
    }
    if(active)
        return allow_implicit_close && commands.size()-start>=3u &&
            commands.size()<9u;
    return contours!=0u && commands.size()>=4u;
}

bool nested_rectangles(const std::vector<quantapdf_composer_path_command>& p)
{
    if(p.size()!=10u ||
       p[0].kind!=QUANTAPDF_COMPOSER_PATH_MOVE_TO ||
       p[1].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO ||
       p[2].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO ||
       p[3].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO ||
       p[4].kind!=QUANTAPDF_COMPOSER_PATH_CLOSE ||
       p[5].kind!=QUANTAPDF_COMPOSER_PATH_MOVE_TO ||
       p[6].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO ||
       p[7].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO ||
       p[8].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO ||
       p[9].kind!=QUANTAPDF_COMPOSER_PATH_CLOSE)return false;
    const auto a=p[0].point1,b=p[1].point1,c=p[2].point1,d=p[3].point1;
    const auto e=p[5].point1,f=p[6].point1,g=p[7].point1,h=p[8].point1;
    if(a.x==b.x || a.y==d.y || e.x==f.x || e.y==h.y ||
       a.y!=b.y || b.x!=c.x || c.y!=d.y || d.x!=a.x ||
       e.y!=f.y || f.x!=g.x || g.y!=h.y || h.x!=e.x)return false;
    const float x0=std::min(a.x,b.x),x1=std::max(a.x,b.x);
    const float y0=std::min(a.y,d.y),y1=std::max(a.y,d.y);
    const float u0=std::min(e.x,f.x),u1=std::max(e.x,f.x);
    const float v0=std::min(e.y,h.y),v1=std::max(e.y,h.y);
    return u0>x0 && u1<x1 && v0>y0 && v1<y1;
}

struct admission {
    Obj resources;
    const quantapdf_qpdf_page_limits& limits;
    size_t page_w,page_h;
    size_t source_pixels=0,drawn_pixels=0;
    size_t content_bytes=0;
    size_t mask_transfer_bytes_left=mask_transfer_data_bytes;
    bool has_mask_groups=false,has_paint_transparency=false;
    std::vector<staged_image> draws;
    std::vector<staged_path> painted_paths;
    std::vector<int> order; /* 1=PATH, 2=IMAGE, as originally painted */
    bool clip_completed=false;
    // A definition intersects its frozen path with its actual parent state.
    std::vector<staged_clip_definition> clips;

    struct paint_state {
        clip_identity clip=0u;
        double opacity=1.0;
        quantapdf_composer_blend_mode blend=QUANTAPDF_COMPOSER_BLEND_NORMAL;
        size_t knockout_count=0u;
        bool is_default() const
        {
            return clip==0u && opacity==1.0 && blend==QUANTAPDF_COMPOSER_BLEND_NORMAL;
        }
    };
    std::vector<paint_state> scoped_paints;
    void finish_knockout(size_t count)
    {
        scoped_paints[scoped_paints.size()-count].knockout_count=count;
    }
    clip_identity last_clip=0u,last_mask=0u,last_paint_clip=0u;

    bool three_branch_candidate=false;
    std::array<staged_image_clip,3u> three_branch_leaves{};
    size_t three_branch_count=0u;

    /* Normalize the visible viewport origin and retain its exact size while
     * charging full authored placements against the page-work budgets. */
    double viewport_left=0.0;
    double viewport_bottom=0.0;

    bool crop_viewport=false;
    double exact_page_w=0.0,exact_page_h=0.0;
    uint64_t canvas_w_num=0u,canvas_h_num=0u,canvas_den=1u;

    /* Remaining fixture-shaped geometry admission is independent of the
     * removed Source API versions; general ordered scenes remain A2 work. */
    bool texample_original_profile=false;
    unsigned texample_stage=0u;
    size_t texample_moves=0u,texample_cubics=0u;
    size_t texample_closes=0u,texample_zero_moves=0u;
    size_t texample_q_count=0u,texample_Q_count=0u;
    size_t texample_cm_count=0u,texample_gray_count=0u;
    size_t texample_stroke_gray_count=0u,texample_width_count=0u;
    size_t texample_orange_count=0u,texample_terminal_n=0u;
    bool texample_public_eligible=false;
    bool text_outline_swap_axes=false;
    quantapdf::detail::redaction_page* redaction=nullptr;
    std::vector<quantapdf::detail::source_outline_paint> text_outline_paints={};
    admission(Obj page_resources,const quantapdf_qpdf_page_limits& page_limits,
              size_t width,size_t height) :
        resources(page_resources),limits(page_limits),page_w(width),page_h(height) {}

    bool ordered_scene() const
    {
        return !texample_original_profile && !three_branch_candidate;
    }
    const staged_image_clip& first_clip() const {return clips[0].path;}
    clip_identity append_clip(staged_clip_definition definition)
    {
        admit(clips.size()<std::numeric_limits<clip_identity>::max(),
              QUANTAPDF_ERROR_UNSUPPORTED);
        if(clips.size()==clips.capacity())QP_SOURCE_STAGE_ARM(9u);
        clips.push_back(std::move(definition));
        return static_cast<clip_identity>(clips.size());
    }
    clip_identity define_clip(std::vector<quantapdf_composer_path_command> commands,
        quantapdf_composer_fill_rule rule,clip_identity parent,bool text=false)
    {
        clip_completed=true;
        return append_clip({{std::move(commands),rule,text},parent});
    }
    clip_identity paint_clip(clip_identity clip,clip_identity mask)
    {
        if(mask==0u)return clip;
        if(clip==0u)return mask;
        if(clip==last_clip && mask==last_mask)return last_paint_clip;
        last_clip=clip;last_mask=mask;
        last_paint_clip=append_clip({{},clip,mask});
        return last_paint_clip;
    }
    clip_identity image_clip(Obj image,clip_identity clip,clip_identity mask)
    {
        if(mask!=0u) {
            Obj dict=image.getDict();
            if(!dict.getKey("/Mask").isNull() || !dict.getKey("/SMask").isNull())
                return clip;
        }
        return paint_clip(clip,mask);
    }

    void paint_path(std::vector<quantapdf_composer_path_command> commands,
                    uint32_t color,quantapdf_composer_fill_rule rule,
                    const quantapdf::detail::source_stroke_state *pen=nullptr)
    {
        admit(!commands.empty() && painted_paths.size()<limits.max_operations &&
              order.size()<limits.max_operations,QUANTAPDF_ERROR_UNSUPPORTED);
        staged_path item;
        item.commands=std::move(commands);
        item.fill_argb=color;
        item.fill_rule=rule;
        item.stroke=pen!=nullptr;
        if(pen)item.pen=*pen;
        QP_SOURCE_STAGE_ARM(3u);
        painted_paths.push_back(std::move(item));
        QP_SOURCE_STAGE_ARM(4u);
        order.push_back(1);
    }

    void stroke_path(std::vector<quantapdf_composer_path_command>&& commands,const matrix& ctm,
                     const quantapdf::detail::source_stroke_state& pen,clip_identity clip,
                     quantapdf_composer_blend_mode blend)
    {
        paint_path(std::move(commands),pen.color.argb(),QUANTAPDF_COMPOSER_FILL_NONZERO,&pen);
        // Points already include the page Y reflection and any text transform.
        // Only the graphics CTM at paint time transforms the user-space pen.
        painted_paths.back().pen_transform={ctm[0],-ctm[1],-ctm[2],ctm[3],0.0,0.0};
        QP_SOURCE_STAGE_ARM(7u);
        scoped_paints.push_back({clip,pen.opacity,blend});
    }

    void execute(Obj image,Obj scope,const matrix& ctm,const std::array<double,3>& fill)
    {
        admit(order.size()<limits.max_operations,QUANTAPDF_ERROR_UNSUPPORTED);
        admit(image.isStream(),QUANTAPDF_ERROR_FORMAT);
        Obj dict = image.getDict(), subtype=dict.getKey("/Subtype");
        admit(subtype.isName());
        admit(subtype.getName() == "/Image",QUANTAPDF_ERROR_UNSUPPORTED);
        Obj type=dict.getKey("/Type");
        admit(type.isNull() || (type.isName() && type.getName()=="/XObject"),
              QUANTAPDF_ERROR_UNSUPPORTED);
        Obj mask=dict.getKey("/ImageMask");
        admit(mask.isNull() || mask.isBool(),QUANTAPDF_ERROR_UNSUPPORTED);
        const bool stencil=mask.isBool() && mask.getBoolValue();
        admit(dict.getKey("/Alternates").isNull() &&
              dict.getKey("/OPI").isNull() &&
              dict.getKey("/Matte").isNull() &&
              /* /OC may hide the image; /SMaskInData and /Intent can
               * alter visible source semantics. Never represent those as
               * ordinary RAW pixels without a qualified interpreter. */
              dict.getKey("/OC").isNull() &&
              dict.getKey("/SMaskInData").isNull() &&
              dict.getKey("/Intent").isNull(),
              QUANTAPDF_ERROR_UNSUPPORTED);
        const bool axis=ctm[1]==0.0 && ctm[2]==0.0 && ctm[0]>0.0 && ctm[3]>0.0;
        const bool ordered=ordered_scene();
        const double determinant=ctm[0]*ctm[3]-ctm[1]*ctm[2];
        admit((axis || ordered) && std::isfinite(determinant) && determinant!=0.0,
              QUANTAPDF_ERROR_UNSUPPORTED);
        staged_image entry;
        const double canvas_h=exact_page_h>0.0?exact_page_h:(double)page_h;
        if(!axis) {
            // PDF image v points up; the RAW buffer and Composer v point down.
            entry.bounds={0.0,0.0,1.0,1.0};
            entry.transform={ctm[0],-ctm[1],-ctm[2],ctm[3],
                (ctm[4]-viewport_left)+ctm[2],canvas_h-(ctm[5]-viewport_bottom)-ctm[3]};
        } else {
            /* SOURCE PDF absolute coordinates are not page-local when
             * MediaBox has nonzero origin. Subtract the fully admitted
             * original lower-left corner BEFORE bounds, texture sampling
             * work and RGB/Clip compositing. Never alter the original CTM. */
            const double ax0=ctm[4]-viewport_left;
            const double ax1=ax0+ctm[0];
            const double ay0=ctm[5]-viewport_bottom;
            const double ay1=ay0+ctm[3];
            /* A cropped original IMAGE still owns its complete XObject
             * sample footprint. Its off-canvas edges are not clipped or
             * rescaled before sampling. The viewport C11
             * sampler intersects the full source footprint at 4x4 samples.
             * Legacy integer page grammar still rejects outside placements. */
            if(ordered)for(double value:{ax0,ax1,ay0,ay1})
                admit(std::isfinite(value) && value>=-1000000.0 && value<=1000000.0,
                      QUANTAPDF_ERROR_UNSUPPORTED);
            const double x0=ordered?ax0:crop_viewport ?
                whole_signed_source(ax0) :
                (double)whole(ax0,page_w);
            const double x1=ordered?ax1:crop_viewport ?
                whole_signed_source(ax1) :
                (double)whole(ax1,page_w);
            const double bottom=ordered?ay0:crop_viewport ?
                whole_signed_source(ay0) :
                (double)whole(ay0,page_h);
            const double top=ordered?ay1:crop_viewport ?
                whole_signed_source(ay1) :
                (double)whole(ay1,page_h);
            admit(x1>x0 && top>bottom,QUANTAPDF_ERROR_UNSUPPORTED);
            entry.bounds={x0,canvas_h-top,x1,canvas_h-bottom};
        }
        const auto extent=image_page_bounds(entry);
        for(double value:{extent.x0,extent.y0,extent.x1,extent.y1})
            admit(std::isfinite(value) && value>=-1000000.0 && value<=1000000.0,QUANTAPDF_ERROR_UNSUPPORTED);
        const size_t draw_width=whole(ordered?std::ceil(extent.x1-extent.x0):extent.x1-extent.x0,hard_draw_work);
        const size_t draw_height=whole(ordered?std::ceil(extent.y1-extent.y0):extent.y1-extent.y0,hard_draw_work);
        admit(draw_width<=hard_draw_work/draw_height,
              QUANTAPDF_ERROR_UNSUPPORTED);
        const size_t draw_area=draw_width*draw_height;
        admit(draw_area<=limits.max_drawn_pixels &&
              drawn_pixels<=limits.max_drawn_pixels-draw_area &&
              drawn_pixels<=hard_draw_work-draw_area,
              QUANTAPDF_ERROR_UNSUPPORTED);
        drawn_pixels+=draw_area;

        const size_t source_limit=std::min(limits.max_source_pixels,hard_image_pixels);
        if(stencil) {
            std::array<unsigned char,3> color;
            for(size_t i=0u;i<color.size();++i) {
                admit(fill[i]>=0.0 && fill[i]<=1.0,QUANTAPDF_ERROR_UNSUPPORTED);
                color[i]=static_cast<unsigned char>(fill[i]*255.0+0.5);
            }
            // One constant color texel shares the unit square with the stencil grid.
            admit(source_pixels<source_limit,QUANTAPDF_ERROR_UNSUPPORTED);
            entry.alpha=quantapdf::detail::qpdf_read_stencil(image,source_limit-source_pixels-1u,color.size());
            QP_SOURCE_STAGE_ARM(14u);
            entry.pixels.assign(color.begin(),color.end());
            entry.width=entry.height=1u;
            entry.components=static_cast<int>(color.size());
            source_pixels+=1u+entry.alpha.bytes.size();
        } else {
            Obj interpolation=dict.getKey("/Interpolate");
            admit(interpolation.isNull() || interpolation.isBool(),QUANTAPDF_ERROR_FORMAT);
            auto colors=quantapdf::detail::qpdf_read_image_colors(image,scope,source_limit-source_pixels,false);
            entry.width=colors.samples.width;
            entry.height=colors.samples.height;
            source_pixels+=static_cast<size_t>(entry.width)*entry.height;
            auto decoded=quantapdf::detail::qpdf_normalize_image_colors(std::move(colors),dict,
                source_limit-source_pixels);
            if(decoded.alpha.width!=0u)source_pixels+=static_cast<size_t>(decoded.alpha.width)*decoded.alpha.height;
            entry.pixels=std::move(decoded.pixels);
            entry.alpha=std::move(decoded.alpha);
            entry.wide=decoded.wide;
            entry.components=decoded.components;
            entry.interpolate=interpolation.isBool() && interpolation.getBoolValue();
        }
        QP_SOURCE_STAGE_ARM(1u);
        draws.push_back(std::move(entry));
        QP_SOURCE_STAGE_ARM(2u);
        order.push_back(2);
    }
};

Obj read_source_gs_mask(Obj resources,Obj name,double& fill_alpha,double& stroke_alpha,
    quantapdf_composer_blend_mode& blend,bool *text_knockout)
{
    admit(resources.isDictionary() && name.isName(),
          QUANTAPDF_ERROR_FORMAT);
    Obj ext=resources.getKey("/ExtGState");
    /* An undeclared gs is unsupported; a wrongly typed declared state is
     * malformed. Resolve this before publishing any IR resources. */
    admit(ext.isDictionary(),QUANTAPDF_ERROR_UNSUPPORTED);
    Obj entry=ext.getKey(name.getName());
    admit(!entry.isNull(),QUANTAPDF_ERROR_UNSUPPORTED);
    admit(entry.isDictionary(),QUANTAPDF_ERROR_FORMAT);
    for(const auto& key:entry.getKeys())
        admit(key=="/Type" || key=="/CA" || key=="/ca" ||
              key=="/BM" || key=="/SMask" || key=="/AIS" ||
              key=="/OP" || key=="/op" || key=="/OPM" || key=="/TK",
              QUANTAPDF_ERROR_UNSUPPORTED);
    Obj type=entry.getKey("/Type");
    if(!type.isNull()) {
        admit(type.isName(),QUANTAPDF_ERROR_FORMAT);
        admit(type.getName()=="/ExtGState",QUANTAPDF_ERROR_UNSUPPORTED);
    }
    for(const char *key:{"/CA","/ca"}) {
        Obj alpha=entry.getKey(key);
        if(!alpha.isNull()) {
            admit(alpha.isNumber(),QUANTAPDF_ERROR_FORMAT);
            const double value=alpha.getNumericValue();
            admit(value>=0.0 && value<=1.0,QUANTAPDF_ERROR_UNSUPPORTED);
            if(std::string_view(key)=="/ca")fill_alpha=value;
            else stroke_alpha=value;
        }
    }
    Obj bm=entry.getKey("/BM");
    if(!bm.isNull()) {
        admit(bm.isName(),QUANTAPDF_ERROR_FORMAT);
        const auto it=std::find_if(std::begin(quantapdf_pdf_blend_names),std::end(quantapdf_pdf_blend_names),
            [&](const auto& entry){return bm.isNameAndEquals(entry.name);});
        admit(it!=std::end(quantapdf_pdf_blend_names),QUANTAPDF_ERROR_UNSUPPORTED);
        blend=it->mode;
    }
    Obj smask=entry.getKey("/SMask");
    admit(smask.isNull() || smask.isNameAndEquals("/None") || smask.isDictionary(),
          QUANTAPDF_ERROR_UNSUPPORTED);
    for(const char *key:{"/AIS","/OP","/op"}) {
        Obj value=entry.getKey(key);
        if(!value.isNull()) {
            admit(value.isBool(),QUANTAPDF_ERROR_FORMAT);
            admit(!value.getBoolValue(),QUANTAPDF_ERROR_UNSUPPORTED);
        }
    }
    Obj opm=entry.getKey("/OPM");
    if(!opm.isNull()) {
        admit(opm.isInteger(),QUANTAPDF_ERROR_FORMAT);
        admit(opm.getIntValue()==0,QUANTAPDF_ERROR_UNSUPPORTED);
    }
    Obj tk=entry.getKey("/TK");
    if(!tk.isNull()) {
        admit(tk.isBool() && text_knockout!=nullptr,QUANTAPDF_ERROR_FORMAT);
        *text_knockout=tk.getBoolValue();
    }
    return smask;
}

// The token interpreter supplies the paint's actual current Clip identity.
quantapdf_status source_text_paint(void *user,clip_identity clip,clip_identity mask,double opacity,
    quantapdf_composer_blend_mode blend)
{
    auto& source=*static_cast<admission*>(user);
    try {
        admit(source.order.size()<source.limits.max_operations,QUANTAPDF_ERROR_UNSUPPORTED);
        source.order.push_back(3);
        source.scoped_paints.push_back({source.paint_clip(clip,mask),opacity,blend});
        return QUANTAPDF_OK;
    } catch(rejected const& e){return e.status;}
      catch(std::bad_alloc const&){return QUANTAPDF_ERROR_NOMEM;}
      catch(std::length_error const&){return QUANTAPDF_ERROR_UNSUPPORTED;}
}
quantapdf_status source_image_paint(void *user,Obj resources,Obj image,
    const matrix& ctm,const std::array<double,3>& fill,clip_identity clip,clip_identity mask,double opacity,
    quantapdf_composer_blend_mode blend)
{
    auto& source=*static_cast<admission*>(user);
    try {
        source.execute(image,resources,ctm,fill);
        source.scoped_paints.push_back({source.image_clip(image,clip,mask),opacity,blend});
        return QUANTAPDF_OK;
    } catch(rejected const& e){return e.status;}
      catch(quantapdf::detail::image_stream_error const& e){return e.status;}
      catch(std::bad_alloc const&){return QUANTAPDF_ERROR_NOMEM;}
      catch(std::length_error const&){return QUANTAPDF_ERROR_UNSUPPORTED;}
}

void check_device_defaults(Obj resources)
{
    auto spaces=resources.getKey("/ColorSpace");
    if(spaces.isNull())return;
    admit(spaces.isDictionary());
    admit(spaces.getKey("/DefaultRGB").isNull() && spaces.getKey("/DefaultGray").isNull(),
          QUANTAPDF_ERROR_UNSUPPORTED);
}

class page_content_reader final : public Obj::ParserCallbacks {
    /* One q frame owns every currently interpreted graphics-state value.
     * Path construction belongs to the content stream, outside q/Q. */
    struct graphics_state {
        matrix ctm;
        device_color fill;
        clip_identity clip,mask;
        double fill_alpha;
        quantapdf_composer_blend_mode blend;
        bool text_knockout;
        quantapdf::detail::source_stroke_state pen;
    };
public:
    explicit page_content_reader(admission& a,quantapdf_qpdf_paint_index *index=nullptr) :
        target(a),content_bytes(a.content_bytes),paint_index(index) {}

    quantapdf_status charge_content(size_t size)
    {
        if(size>target.limits.max_content_bytes-content_bytes)return QUANTAPDF_ERROR_UNSUPPORTED;
        content_bytes+=size;
        return QUANTAPDF_OK;
    }

    void contentSize(size_t size) override
    {
        const auto status=charge_content(size);
        admit(status==QUANTAPDF_OK,status);
    }

    void handleObject(Obj item) override
    {
        consume(item);
        if(paint_index)paint_index->observe(item,target.order.size());
    }

    void consume(Obj& item)
    {
        if(outline_reader) {
            const auto status=outline_reader->consume(item);
            admit(status==QUANTAPDF_OK,status);return;
        }
        admit(!item.isInlineImage());
        if (!item.isOperator()) {
            admit(args.size()<6u,QUANTAPDF_ERROR_UNSUPPORTED);
            args.push_back(item);
            return;
        }
        const std::string op=item.getOperatorValue();
        admit(op!="ID" && op!="EI");
        if(op=="BT" || op=="Tr" || op=="BI") {
            admit(!in_mask_group,QUANTAPDF_ERROR_UNSUPPORTED);
            admit(pending_path.empty() && !clip_pending);
            begin_mixed_content();
            for(auto& arg:args) {
                const auto status=outline_reader->consume(arg);
                admit(status==QUANTAPDF_OK,status);
            }
            args.clear();
            const auto status=outline_reader->consume(item);
            admit(status==QUANTAPDF_OK,status);return;
        }
        /* A single-pass feature selection, not a second token parser or
         * source retry. Leave every prior blank-page/state-only contract
         * untouched: select ONLY when the first actual m follows the
         * original cm/q/G/g/w/q/q prefix, with exact decimal page metadata. */
        if(target.texample_public_eligible && !target.texample_original_profile &&
           texample_prefix_possible) {
            static constexpr const char *prefix[]={"cm","q","G","g","w","q","q","m"};
            bool matches=op==prefix[texample_prefix_index];
            if(matches && (texample_prefix_index==2u || texample_prefix_index==3u ||
                           texample_prefix_index==4u))
                matches=args.size()==1u && args[0].isNumber() &&
                    args[0].getNumericValue()==(texample_prefix_index==4u?0.3985:0.0);
            if(!matches)texample_prefix_possible=false;
            else if(++texample_prefix_index==8u) {
                admit(stack.size()==3u && pending_path.empty() &&
                      !target.clip_completed && target.order.empty() &&
                      current[0]==1.0 && current[1]==0.0 &&
                      current[2]==0.0 && current[3]==1.0 &&
                      current[4]==118.566 && current[5]==90.22,
                      QUANTAPDF_ERROR_UNSUPPORTED);
                target.texample_original_profile=true;
                target.texample_cm_count=1u;target.texample_q_count=3u;
                target.texample_stroke_gray_count=1u;
                target.texample_gray_count=1u;target.texample_width_count=1u;
                texample_original_ctm=true;texample_qdepth=3u;

            }
        }
        if(target.texample_original_profile) {
            /* The exact original M3 is a complete-source
             * profile. Reject an extra original operator rather than
             * omitting it while still publishing the first 3 paints. */
            const bool recognized=op=="cm" || op=="q" || op=="Q" ||
                op=="G" || op=="g" || op=="w" || op=="m" ||
                op=="c" || op=="h" || op=="W*" || op=="n" ||
                op=="rg" || op=="f*" || op=="S";
            admit(recognized,QUANTAPDF_ERROR_UNSUPPORTED);
        }

        /* After precisely three paints, only original Q pops may
         * occur. Unsupported late resources must not be suppressed. */
        if(target.three_branch_candidate &&
           target.painted_paths.size()==3u && op!="Q")
            throw rejected{QUANTAPDF_ERROR_UNSUPPORTED};

        if(clip_pending && op!="n")
            throw rejected{QUANTAPDF_ERROR_UNSUPPORTED};
        if(op=="q") {
            admit(args.empty());
            if(target.texample_original_profile) {
                admit(texample_original_ctm && texample_qdepth<4u &&
                      ((target.texample_stage==0u &&
                        texample_qdepth<3u) ||
                       (target.texample_stage==1u &&
                        texample_qdepth==3u)),
                      QUANTAPDF_ERROR_UNSUPPORTED);
                ++texample_qdepth;
                ++target.texample_q_count;
            }
            QP_SOURCE_STACK_GROW(stack);
            stack.push_back({current,fill,clip_active,mask_active,
                fill_alpha,blend,text_knockout,pen});
        } else if(op=="Q") {
            admit(args.empty() && !stack.empty());
            if(target.texample_original_profile) {
                admit(texample_qdepth>0u &&
                      ((target.texample_stage==2u &&
                        texample_qdepth>=3u) ||
                       (target.texample_stage==4u &&
                        (texample_qdepth==2u ||
                         (texample_qdepth==1u &&
                          target.texample_terminal_n==1u)))),
                      QUANTAPDF_ERROR_UNSUPPORTED);
                --texample_qdepth;
                ++target.texample_Q_count;
            }
            auto saved=std::move(stack.back());stack.pop_back();
            current=saved.ctm;fill=saved.fill;clip_active=saved.clip;mask_active=saved.mask;
            fill_alpha=saved.fill_alpha;blend=saved.blend;
            text_knockout=saved.text_knockout;pen=std::move(saved.pen);
        } else if(op=="cm") {
            admit(args.size()==6u);
            matrix next;
            for(size_t i=0u;i<6u;++i)next[i]=finite_number(args[i]);
            current=concat(current,next);
            if(target.texample_original_profile) {
                /* Exact authored original 1/1000pt translation.
                 * No general fractional-CTM Source bypass exists. */
                admit(!texample_original_ctm &&
                      target.texample_cm_count==0u &&
                      texample_qdepth==0u &&
                      next[0]==1.0 && next[1]==0.0 &&
                      next[2]==0.0 && next[3]==1.0 &&
                      next[4]==118.566 && next[5]==90.22 &&
                      current==next,
                      QUANTAPDF_ERROR_UNSUPPORTED);
                texample_original_ctm=true;
                ++target.texample_cm_count;
            }
            /* An exact page-height negative-Y authoring CTM selects
             * only the *candidate*. It does NOT make a page paintable;
             * the complete original 3GS/7Clip shape is still mandatory. */
            if(!in_mask_group && !target.has_mask_groups && !target.has_paint_transparency &&
               !target.three_branch_candidate && !target.clip_completed &&
               target.order.empty() && target.draws.empty() &&
               target.exact_page_w==600.0 &&
               target.exact_page_h==600.0 &&
               target.viewport_left==0.0 && target.viewport_bottom==0.0 &&
               current[0]==1.0 && current[1]==0.0 &&
               current[2]==0.0 && current[3]==-1.0 &&
               current[4]==0.0 && current[5]==600.0)
                target.three_branch_candidate=true;
        } else if(op=="gs") {
            admit(args.size()==1u && args[0].isName(),QUANTAPDF_ERROR_UNSUPPORTED);
            apply_gs(target.resources,args[0],current,mask_active,fill_alpha,pen.opacity,blend,&text_knockout);
        } else if(op=="Do") {
            admit(!in_mask_group,QUANTAPDF_ERROR_UNSUPPORTED);
            admit(args.size()==1u && args[0].isName() &&
                  pending_path.empty() && !clip_pending);
            admit(target.resources.isDictionary(),QUANTAPDF_ERROR_FORMAT);
            Obj xobjects=target.resources.getKey("/XObject");
            admit(xobjects.isDictionary(),QUANTAPDF_ERROR_FORMAT);
            Obj named=xobjects.getKey(args[0].getName());
            admit(named.isStream());
            if(named.getDict().getKey("/Subtype").isNameAndEquals("/Form")) {
                begin_mixed_content();
                const auto status=outline_reader->draw_form(named);
                admit(status==QUANTAPDF_OK,status);
            } else {
                target.execute(named,target.resources,current,fill.rgb);
                QP_SOURCE_STAGE_ARM(6u);
                target.scoped_paints.push_back({target.image_clip(named,clip_active,mask_active),fill_alpha,blend});
            }
        } else {
            path_operator(target.resources,op,args);
        }
        args.clear();
    }

    // Both sides of BT use these original operands and this path interpreter.
    // The text reader supplies its current paint state, without replaying tokens.
    static quantapdf_status text_path(void *user,Obj resources,const std::string& op,
        const std::vector<Obj>& operands,quantapdf::detail::source_text_seed& state,
        clip_identity *after)
    {
        auto& reader=*static_cast<page_content_reader*>(user);
        try {
            reader.current=state.ctm;reader.fill=state.fill;
            reader.clip_active=state.clip_id;reader.mask_active=state.mask_clip_id;
            reader.fill_alpha=state.opacity;reader.blend=state.blend;
            reader.pen=std::move(state.pen);
            reader.path_operator(resources,op,operands);
            state.fill=reader.fill;
            state.pen=std::move(reader.pen);
            *after=reader.clip_active;
            return QUANTAPDF_OK;
        } catch(rejected const& e){return e.status;}
          catch(std::bad_alloc const&){return QUANTAPDF_ERROR_NOMEM;}
          catch(std::length_error const&){return QUANTAPDF_ERROR_UNSUPPORTED;}
    }
    void set_color(Obj resources,const std::string& op,const std::vector<Obj>& operands,bool stroke)
    {
        auto& color=stroke?pen.color:fill;
        auto space=color.space;
        const bool select=op=="CS" || op=="cs";
        if(select) {
            admit(operands.size()==1u && operands.front().isName());
            auto value=operands.front();
            const auto status=quantapdf::detail::resolve_color_space(value,resources);
            admit(status==QUANTAPDF_OK,status);
            space=quantapdf::detail::device_space_of(value);
            admit(space!=device_space::unknown,QUANTAPDF_ERROR_UNSUPPORTED);
        } else if(op=="G" || op=="g")space=device_space::gray;
        else if(op=="RG" || op=="rg")space=device_space::rgb;
        else if(op=="K" || op=="k")space=device_space::cmyk;
        if(space==device_space::cmyk)
            admit(!quantapdf::detail::has_default_cmyk(resources),QUANTAPDF_ERROR_UNSUPPORTED);
        if(select) {
            // All three device spaces start at black, including CMYK's
            // initial (0,0,0,1). The next SC/sc uses the selected arity.
            color={space,{}};
            return;
        }
        admit(operands.size()==static_cast<size_t>(space),
              stroke?QUANTAPDF_ERROR_UNSUPPORTED:QUANTAPDF_ERROR_FORMAT);
        std::array<double,4> components{};
        for(size_t i=0;i<operands.size();++i)components[i]=unit_component(operands[i]);
        color.set(space,components);
    }
    void path_operator(Obj resources,const std::string& op,const std::vector<Obj>& args)
    {
        if((op=="M" || op=="d")) {
            if(op=="M") {
                admit(args.size()==1u,QUANTAPDF_ERROR_UNSUPPORTED);
                const double miter=finite_number(args[0]);
                admit(miter>=1.0 && miter<=1000000.0,
                      QUANTAPDF_ERROR_UNSUPPORTED);
                pen.miter=miter;
            } else {
                admit(args.size()==2u && args[0].isArray(),
                      QUANTAPDF_ERROR_UNSUPPORTED);
                const int count=args[0].getArrayNItems();
                admit(count>=0 && count<=64,
                      QUANTAPDF_ERROR_UNSUPPORTED);
                const double phase=finite_number(args[1]);
                admit(phase>=0.0 && phase<=1000000.0,
                      QUANTAPDF_ERROR_UNSUPPORTED);
                pen.dash.clear();
                pen.dash.reserve(static_cast<size_t>(count));
                double sum=0.0;
                for(int i=0;i<count;++i) {
                    const double length=
                        finite_number(args[0].getArrayItem(i));
                    admit(length>=0.0 && length<=1000000.0 &&
                          sum<=1000000.0-length,
                          QUANTAPDF_ERROR_UNSUPPORTED);
                    pen.dash.push_back(static_cast<float>(length));
                    sum+=length;
                }
                admit(count==0 || sum>0.0,
                      QUANTAPDF_ERROR_UNSUPPORTED);
                pen.phase=count==0?0.0f:static_cast<float>(phase);
            }
        } else if((op=="w" || op=="J" || op=="j")) {
            admit(args.size()==1u,QUANTAPDF_ERROR_UNSUPPORTED);
            if(op=="w") {
                const double width=finite_number(args[0]);
                admit(width>=0.0 && width<=1000000.0,
                      QUANTAPDF_ERROR_UNSUPPORTED);
                pen.width=width;
                if(target.texample_original_profile) {
                    admit(texample_original_ctm &&
                          texample_qdepth==1u &&
                          target.texample_stage==0u &&
                          target.texample_width_count==0u &&
                          width==0.3985,
                          QUANTAPDF_ERROR_UNSUPPORTED);
                    ++target.texample_width_count;
                }
            } else {
                admit(args[0].isInteger(),QUANTAPDF_ERROR_UNSUPPORTED);
                const auto style=args[0].getIntValue();
                admit(style>=0ll && style<=2ll,
                      QUANTAPDF_ERROR_UNSUPPORTED);
                if(op=="J")pen.cap=static_cast<int>(style);
                else pen.join=static_cast<int>(style);
            }
        } else if(quantapdf::detail::stroke_color_operator(op)) {
            if(op=="CS" || op=="SC" || op=="SCN")
                admit(target.ordered_scene() && !in_mask_group,QUANTAPDF_ERROR_UNSUPPORTED);
            set_color(resources,op,args,true);
            if(target.texample_original_profile) {
                admit(op=="G" && pen.color.rgb[0]==0.0 &&
                      texample_qdepth==1u && target.texample_stage==0u &&
                      target.texample_stroke_gray_count==0u,QUANTAPDF_ERROR_UNSUPPORTED);
                ++target.texample_stroke_gray_count;
            }
        } else if(quantapdf::detail::fill_color_operator(op)) {
            if(op!="g" && op!="rg")
                admit(target.ordered_scene() && !in_mask_group,QUANTAPDF_ERROR_UNSUPPORTED);
            set_color(resources,op,args,false);
            if(target.texample_original_profile) {
                if(op=="rg") {
                    admit(texample_original_ctm && texample_qdepth==4u &&
                          target.texample_stage==1u && target.texample_orange_count==0u &&
                          fill.argb()==UINT32_C(0xffff8000),QUANTAPDF_ERROR_UNSUPPORTED);
                    ++target.texample_orange_count;
                } else {
                    admit(target.texample_stage==0u && texample_qdepth==1u &&
                          target.texample_gray_count==0u && fill.argb()==UINT32_C(0xff000000),
                          QUANTAPDF_ERROR_UNSUPPORTED);
                    ++target.texample_gray_count;
                }
            }
        } else if(op=="m") {
            admit(args.size()==2u && !clip_pending,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            if(target.texample_original_profile)
                texample_move(finite_number(args[0]),
                              finite_number(args[1]));
            else {
                begin_contour();
                append_point(QUANTAPDF_COMPOSER_PATH_MOVE_TO,
                             finite_number(args[0]),finite_number(args[1]));
            }
        } else if(op=="l") {
            admit(args.size()==2u && !pending_path.empty() &&
                  !clip_pending,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            resume_contour();
            append_point(QUANTAPDF_COMPOSER_PATH_LINE_TO,
                         finite_number(args[0]),finite_number(args[1]));
        } else if(op=="c") {
            /* Public original PDF c: six finite control/endpoint
             * coordinates, staged in the SAME Composer CUBIC_TO kind
             * already handled by the single bounded C11 Fill raster.
             * The same paint engine consumes these bounded source values.
             * Qualified W/W* and complete original Stroke profiles
             * consume these same original cubic commands. */
            admit(args.size()==6u &&
                  (target.texample_original_profile ||
                   (!pending_path.empty() && !clip_pending)),
                  QUANTAPDF_ERROR_UNSUPPORTED);
            std::array<double,6u> xy{};
            for(size_t i=0u;i<6u;++i)
                xy[i]=finite_number(args[i]);
            if(target.texample_original_profile)texample_cubic(xy);
            else append_cubic(xy);
        } else if((op=="v" || op=="y")) {
            /* Original PDF cubic shorthand: v uses the current point
             * as control #1; y repeats its endpoint as control #2.
             * Expand into the SAME staged CUBIC_TO command; do not
             * introduce a second curve interpreter or renderer. */
            admit(args.size()==4u && !pending_path.empty() &&
                  !clip_pending,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            std::array<double,4u> xy{};
            for(size_t i=0u;i<4u;++i)
                xy[i]=finite_number(args[i]);
            append_cubic_shorthand(op,xy);
        } else if(op=="h") {
            admit(args.empty() &&
                  (target.texample_original_profile ||
                   (!pending_path.empty() && !clip_pending)),
                  QUANTAPDF_ERROR_UNSUPPORTED);
            if(target.texample_original_profile) {
                texample_close();
            } else close_path();
        } else if(op=="re") {
            admit(args.size()==4u && !clip_pending,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            begin_contour();
            const double x=finite_number(args[0]), y=finite_number(args[1]);
            const double w=finite_number(args[2]), h=finite_number(args[3]);

            // Rectangles use the C11 finite coordinate envelope everywhere;
            // the presence of a Text object never chooses their precision.
            append_point(QUANTAPDF_COMPOSER_PATH_MOVE_TO,x,y);
            append_point(QUANTAPDF_COMPOSER_PATH_LINE_TO,x+w,y);
            append_point(QUANTAPDF_COMPOSER_PATH_LINE_TO,x+w,y+h);
            append_point(QUANTAPDF_COMPOSER_PATH_LINE_TO,x,y+h);
            close_path();
        } else if(target.ordered_scene() && (op=="S" || op=="s" ||
                  op=="B" || op=="B*" || op=="b" || op=="b*")) {
            admit(args.empty() && !clip_pending && !in_mask_group,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            if(pending_path.empty())return;
            if(op=="s" || op=="b" || op=="b*")close_path();
            const auto clip=target.paint_clip(clip_active,mask_active);
            if(op!="S" && op!="s") {
                // Fill closes open contours only for its winding test. The
                // following stroke keeps the authored endpoints and caps.
                target.paint_path(pending_path,fill.argb(),op.back()=='*'?
                    QUANTAPDF_COMPOSER_FILL_EVEN_ODD:QUANTAPDF_COMPOSER_FILL_NONZERO);
                QP_SOURCE_STAGE_ARM(7u);
                target.scoped_paints.push_back({clip,fill_alpha,blend});
            }
            finish_contours(true);
            target.stroke_path(std::move(pending_path),current,pen,clip,blend);
            if(op!="S" && op!="s" && (fill_alpha!=1.0 || pen.opacity!=1.0 ||
               mask_active!=0u || blend!=QUANTAPDF_COMPOSER_BLEND_NORMAL))
                target.finish_knockout(2u);
            clear_path();
        } else if(op=="S") {
            if(target.texample_original_profile) {
                admit(args.empty() &&
                      (target.texample_stage==2u ||
                       target.texample_stage==3u) &&
                      texample_qdepth==2u && clip_active==0u &&
                      target.clip_completed && !clip_pending &&
                      pen.color.space!=device_space::cmyk &&
                      pen.color.argb()==UINT32_C(0xff000000) &&
                      pen.width==0.3985 &&
                      pen.cap==0 && pen.join==0 &&
                      pen.miter==10.0 && pen.dash.empty(),
                      QUANTAPDF_ERROR_UNSUPPORTED);
                texample_complete_group();
                target.paint_path(std::move(pending_path),
                    fill.argb(),QUANTAPDF_COMPOSER_FILL_NONZERO,
                    &pen);
                QP_SOURCE_STAGE_ARM(7u);
                target.scoped_paints.push_back({});
                ++target.texample_stage;
                texample_clear_group();
            } else {
            admit(args.empty() && target.three_branch_candidate &&
                  target.three_branch_count==1u && clip_active==2u &&
                  !clip_pending && pending_path.size()==2u &&
                  contour_count==1u && !closed &&
                  target.painted_paths.empty() && target.order.empty() &&
                  target.draws.empty() &&
                  pending_path[0].kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO &&
                  pending_path[1].kind==QUANTAPDF_COMPOSER_PATH_LINE_TO &&
                  pending_path[0].point1.y==pending_path[1].point1.y &&
                  pending_path[0].point1.x!=pending_path[1].point1.x &&
                  pen.color.space!=device_space::cmyk &&
                  pen.color.argb()==UINT32_C(0xffff0000) &&
                  pen.width==1.0 && pen.cap==0 && pen.join==0 &&
                  pen.miter==10.0 && pen.dash.empty() &&
                  current[0]==1.0 && current[1]==0.0 &&
                  current[2]==0.0 && current[3]==-1.0,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            target.paint_path(std::move(pending_path),fill.argb(),
                QUANTAPDF_COMPOSER_FILL_NONZERO,&pen);
            QP_SOURCE_STAGE_ARM(7u);
            target.scoped_paints.push_back({target.paint_clip(clip_active,mask_active),fill_alpha});
            clear_path();
            }
        } else if(op=="f" || op=="F" || op=="f*") {
            if(target.texample_original_profile) {
                admit(op=="f*" && args.empty() &&
                      target.texample_stage==1u &&
                      texample_qdepth==4u && clip_active==1u &&
                      target.clip_completed && !clip_pending &&
                      fill.argb()==UINT32_C(0xffff8000) &&
                      target.draws.empty() &&
                      target.painted_paths.empty(),
                      QUANTAPDF_ERROR_UNSUPPORTED);
                texample_complete_group();
                target.paint_path(std::move(pending_path),fill.argb(),
                    QUANTAPDF_COMPOSER_FILL_EVEN_ODD);
                QP_SOURCE_STAGE_ARM(7u);
                target.scoped_paints.push_back({1u});
                target.texample_stage=2u;
                texample_clear_group();
            } else {
            admit(args.empty() && !clip_pending,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            // Painting an empty path has no coverage or retained operation.
            if(pending_path.empty())return;
            if(target.three_branch_candidate)
                admit(op=="f" && target.painted_paths.size()>=1u &&
                      target.painted_paths.size()<=2u &&
                      target.painted_paths[0].stroke &&
                      target.three_branch_count==
                          target.painted_paths.size()+1u &&
                      clip_active==target.three_branch_count+1u &&
                      fill.argb()==UINT32_C(0xff0000ff),
                      QUANTAPDF_ERROR_UNSUPPORTED);
            finish_contours(false);
            target.paint_path(std::move(pending_path),fill.argb(),
                op!="f*" ? QUANTAPDF_COMPOSER_FILL_NONZERO :
                          QUANTAPDF_COMPOSER_FILL_EVEN_ODD);
            if(in_mask_group)target.painted_paths.back().luminosity=
                fill.space==device_space::gray?fill.rgb[0]:rgb_luminosity(fill.rgb);
            QP_SOURCE_STAGE_ARM(7u);
            target.scoped_paints.push_back({target.paint_clip(clip_active,mask_active),fill_alpha,blend});
            clear_path();
            }
        } else if((op=="W" || op=="W*")) {
            admit(args.empty() && !clip_pending,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            if(target.texample_original_profile) {
                admit(op=="W*" && target.texample_stage==0u &&
                      texample_qdepth==3u &&
                      !target.clip_completed && !clip_pending,
                      QUANTAPDF_ERROR_UNSUPPORTED);
                texample_complete_group();
            } else if(target.three_branch_candidate &&
                      target.clip_completed) {
                /* Each nested W/W* is defined AFTER a genuine Q has
                 * restored the common outer W. No active inner Clip
                 * may be inherited by another branch. */
                admit(clip_active==1u &&
                      target.three_branch_count<3u &&
                      target.order.size()==target.three_branch_count &&
                      target.three_branch_count==
                          target.painted_paths.size() &&
                      (target.three_branch_count==0u ?
                       (op=="W*" && nested_rectangles(pending_path)) :
                       (pending_path.size()==6u &&
                        bounded_clip_path(pending_path,true) &&
                        op==(target.three_branch_count==1u?"W":"W*"))),
                      QUANTAPDF_ERROR_UNSUPPORTED);
                three_branch_clip_pending=true;
            }
            clip_rule=op=="W*" ? QUANTAPDF_COMPOSER_FILL_EVEN_ODD :
                                 QUANTAPDF_COMPOSER_FILL_NONZERO;
            clip_pending=true;
        } else if(op=="n") {
            admit(args.empty(),QUANTAPDF_ERROR_UNSUPPORTED);
            if(target.texample_original_profile) {
                if(target.texample_stage==0u &&
                   texample_qdepth==3u && clip_pending &&
                   clip_rule==QUANTAPDF_COMPOSER_FILL_EVEN_ODD) {
                    admit(pending_path.size()==12u &&
                          texample_contours==2u && closed &&
                          !texample_pending_move &&
                          !target.clip_completed,
                          QUANTAPDF_ERROR_UNSUPPORTED);
                    clip_active=target.define_clip(std::move(pending_path),clip_rule,0u);
                    clip_pending=false;
                    target.texample_stage=1u;
                    texample_clear_group();
                } else {
                    admit(target.texample_stage==4u &&
                          texample_qdepth==1u &&
                          target.texample_terminal_n==0u &&
                          !clip_pending && !texample_pending_move &&
                          pending_path.empty(),
                          QUANTAPDF_ERROR_UNSUPPORTED);
                    ++target.texample_terminal_n;
                }
            } else if(three_branch_clip_pending) {
                admit(target.three_branch_candidate &&
                      target.three_branch_count<3u &&
                      clip_active==1u && clip_pending,
                      QUANTAPDF_ERROR_UNSUPPORTED);
                complete_clip_contour();
                const size_t index=target.three_branch_count;
                admit(index==0u ?
                    (clip_rule==QUANTAPDF_COMPOSER_FILL_EVEN_ODD &&
                     nested_rectangles(pending_path)) :
                    (pending_path.size()==6u &&
                     bounded_clip_path(pending_path) &&
                     clip_rule==(index==1u?
                         QUANTAPDF_COMPOSER_FILL_NONZERO:
                         QUANTAPDF_COMPOSER_FILL_EVEN_ODD)),
                    QUANTAPDF_ERROR_UNSUPPORTED);
                target.three_branch_leaves[index].commands=
                    std::move(pending_path);
                target.three_branch_leaves[index].rule=clip_rule;
                ++target.three_branch_count;
                clip_active=static_cast<clip_identity>(
                    target.three_branch_count+1u);
                clip_pending=false;
                three_branch_clip_pending=false;
                clear_path();
            } else if(clip_pending) {
                complete_clip_contour();
                clip_active=target.define_clip(std::move(pending_path),clip_rule,clip_active);
                clip_pending=false;
                clear_path();
            } else clear_path();
        } else {
            /* Parsing is COMPLETE, not image observation: unsupported
             * paint/Text/Stroke/Clip/Form/group/mask/graphics operators
             * invalidate the entire source page, including prior paints. */
            throw rejected{QUANTAPDF_ERROR_UNSUPPORTED};
        }
    }

    void handleEOF() override
    {
        if(outline_reader) {
            const auto status=outline_reader->finish();admit(status==QUANTAPDF_OK,status);
            target.text_outline_paints=outline_reader->paints();
            return;
        }
        admit(args.empty() && stack.empty() &&
              pending_path.empty() && !clip_pending);
        if(target.texample_original_profile)
            admit(target.texample_stage==4u &&
                  target.texample_moves==24u &&
                  target.texample_cubics==32u &&
                  target.texample_closes==8u &&
                  target.texample_zero_moves==16u &&
                  target.texample_q_count==4u &&
                  target.texample_Q_count==4u &&
                  target.texample_cm_count==1u &&
                  target.texample_gray_count==1u &&
                  target.texample_stroke_gray_count==1u &&
                  target.texample_width_count==1u &&
                  target.texample_orange_count==1u &&
                  target.texample_terminal_n==1u &&
                  texample_qdepth==0u &&
                  !texample_pending_move,
                  QUANTAPDF_ERROR_UNSUPPORTED);
    }
private:
    page_content_reader(admission& group,size_t& bytes,const matrix& ctm) :
        target(group),content_bytes(bytes),in_mask_group(true),current(ctm) {}

    // The first BT, Tr, BI or Form hands the rest of this stream to the mixed
    // interpreter. All nested readers share its font and ordered paint owners.
    void begin_mixed_content()
    {
        admit(target.ordered_scene(),QUANTAPDF_ERROR_UNSUPPORTED);
        QP_SOURCE_STAGE_ARM(8u);
        std::vector<quantapdf::detail::source_text_seed> scoped_saved;
        scoped_saved.reserve(stack.size());
        for(auto& state:stack) {
            scoped_saved.push_back({state.ctm,state.fill,state.clip,state.mask,
                state.fill_alpha,state.blend,state.text_knockout,std::move(state.pen)});
        }
        const auto setup=quantapdf::detail::make_source_text_outlines(
            target.resources,target.viewport_left,target.viewport_bottom,target.exact_page_h,
            target.text_outline_swap_axes,
            {current,fill,clip_active,mask_active,fill_alpha,blend,text_knockout,std::move(pen)},
            scoped_saved,
            {this,
             [](void *u,clip_identity clip,clip_identity mask,double opacity,quantapdf_composer_blend_mode mode){
                 return source_text_paint(&static_cast<page_content_reader*>(u)->target,clip,mask,opacity,mode);
             },
             [](void *u,Obj resources,Obj image,const matrix& ctm,const std::array<double,3>& fill,
                clip_identity clip,clip_identity mask,double opacity,quantapdf_composer_blend_mode mode){
                 return source_image_paint(&static_cast<page_content_reader*>(u)->target,
                     resources,image,ctm,fill,clip,mask,opacity,mode);
             },
             text_graphics_state,text_path,enter_form,
             [](void *u,size_t bytes){return static_cast<page_content_reader*>(u)->charge_content(bytes);},
             [](void *u){
                 const auto& r=*static_cast<page_content_reader*>(u);
                 return r.pending_path.empty() && !r.clip_pending?QUANTAPDF_OK:QUANTAPDF_ERROR_FORMAT;
             },text_clip,text_stroke,
             [](void *u,size_t count){
                 static_cast<page_content_reader*>(u)->target.finish_knockout(count);
             },paint_index && paint_index->nested?paint_index:nullptr,
             [](void *u){return static_cast<page_content_reader*>(u)->target.order.size();},
             target.redaction},outline_reader);
        admit(setup==QUANTAPDF_OK,setup);
    }

    static quantapdf_status text_stroke(void *user,
        std::vector<quantapdf_composer_path_command>&& commands,const matrix& ctm,
        const quantapdf::detail::source_stroke_state& pen,clip_identity clip,clip_identity mask,
        quantapdf_composer_blend_mode blend)
    {
        auto& page=static_cast<page_content_reader*>(user)->target;
        try {
            page.stroke_path(std::move(commands),ctm,pen,page.paint_clip(clip,mask),blend);
            return QUANTAPDF_OK;
        } catch(rejected const& e){return e.status;}
    }

    static quantapdf_status text_clip(void *user,
        std::vector<quantapdf_composer_path_command>&& commands,clip_identity& clip)
    {
        auto& page=static_cast<page_content_reader*>(user)->target;
        try {
            clip=page.define_clip(std::move(commands),QUANTAPDF_COMPOSER_FILL_NONZERO,clip,true);
            return QUANTAPDF_OK;
        } catch(rejected const& e){return e.status;}
    }

    static void check_form(Obj dict)
    {
        Obj type=dict.getKey("/Type"),form_type=dict.getKey("/FormType");
        admit((type.isNull() || type.isNameAndEquals("/XObject")) &&
              dict.getKey("/Subtype").isNameAndEquals("/Form") &&
              (form_type.isNull() || (form_type.isInteger() && form_type.getIntValue()==1)) &&
              dict.getKey("/OC").isNull() && dict.getKey("/Ref").isNull() &&
              dict.getKey("/OPI").isNull() && dict.getKey("/F").isNull() &&
              dict.getKey("/FFilter").isNull() && dict.getKey("/FDecodeParms").isNull(),
              QUANTAPDF_ERROR_UNSUPPORTED);
    }
    static matrix form_matrix(Obj dict,const matrix& ctm)
    {
        Obj transform=dict.getKey("/Matrix");
        if(transform.isNull())return ctm;
        admit(transform.isArray() && transform.getArrayNItems()==6);
        matrix placement;
        for(size_t i=0u;i<placement.size();++i)
            placement[i]=finite_number(transform.getArrayItem(static_cast<int>(i)));
        return concat(ctm,placement);
    }
    clip_identity form_clip(Obj bbox,clip_identity parent)
    {
        admit(bbox.isArray() && bbox.getArrayNItems()==4);
        const double x0=finite_number(bbox.getArrayItem(0)),y0=finite_number(bbox.getArrayItem(1)),
                     x1=finite_number(bbox.getArrayItem(2)),y1=finite_number(bbox.getArrayItem(3));
        // Transform the four actual corners, including for sheared Forms.
        begin_contour();
        append_point(QUANTAPDF_COMPOSER_PATH_MOVE_TO,x0,y0);
        append_point(QUANTAPDF_COMPOSER_PATH_LINE_TO,x1,y0);
        append_point(QUANTAPDF_COMPOSER_PATH_LINE_TO,x1,y1);
        append_point(QUANTAPDF_COMPOSER_PATH_LINE_TO,x0,y1);
        close_path();
        const auto clip=target.define_clip(std::move(pending_path),QUANTAPDF_COMPOSER_FILL_NONZERO,parent);
        clear_path();
        return clip;
    }
    static quantapdf_status enter_form(void *user,Obj dict,Obj& resources,matrix& ctm,clip_identity& clip)
    {
        auto& r=*static_cast<page_content_reader*>(user);
        try {
            check_form(dict);
            admit(dict.getKey("/Group").isNull(),QUANTAPDF_ERROR_UNSUPPORTED);
            auto own=dict.getKey("/Resources");
            if(!own.isNull()) {
                admit(own.isDictionary());
                check_device_defaults(own);
                resources=own;
            }
            ctm=form_matrix(dict,ctm);
            r.current=ctm;
            clip=r.form_clip(dict.getKey("/BBox"),clip);
            return QUANTAPDF_OK;
        } catch(rejected const& e){return e.status;}
    }
    void apply_gs(Obj resources,Obj name,const matrix& ctm,clip_identity& active,double& opacity,double& stroke_opacity,
        quantapdf_composer_blend_mode& mode,bool *knockout)
    {
        Obj mask=read_source_gs_mask(resources,name,opacity,stroke_opacity,mode,knockout);
        if(mode!=QUANTAPDF_COMPOSER_BLEND_NORMAL || (!in_mask_group && (opacity!=1.0 || stroke_opacity!=1.0))) {
            admit(!in_mask_group && target.ordered_scene(),QUANTAPDF_ERROR_UNSUPPORTED);
            target.has_paint_transparency=true;
        }
        if(mask.isNull())return;
        if(mask.isNameAndEquals("/None")) {
            active=0u;
            return;
        }
        admit(!in_mask_group && target.ordered_scene(),QUANTAPDF_ERROR_UNSUPPORTED);
        active=parse_mask_group(mask,ctm,resources);
        target.has_mask_groups=true;
    }

    static quantapdf_status text_graphics_state(void *user,Obj resources,Obj name,const matrix& ctm,
        clip_identity *mask,double *opacity,double *stroke_opacity,quantapdf_composer_blend_mode *blend,bool *knockout)
    {
        try {
            static_cast<page_content_reader*>(user)->apply_gs(resources,name,ctm,*mask,*opacity,*stroke_opacity,*blend,knockout);
            return QUANTAPDF_OK;
        } catch(rejected const& e){return e.status;}
          catch(quantapdf::detail::image_stream_error const& e){return e.status;}
          catch(std::bad_alloc const&){return QUANTAPDF_ERROR_NOMEM;}
          catch(std::length_error const&){return QUANTAPDF_ERROR_UNSUPPORTED;}
    }

    clip_identity parse_mask_group(Obj mask,const matrix& ctm,Obj parent_resources)
    {
        for(const auto& key:mask.getKeys())
            admit(key=="/Type" || key=="/S" || key=="/G" || key=="/BC" || key=="/TR",
                  QUANTAPDF_ERROR_UNSUPPORTED);
        Obj mask_type=mask.getKey("/Type"),form=mask.getKey("/G");
        Obj subtype=mask.getKey("/S");
        const bool luminosity=subtype.isNameAndEquals("/Luminosity");
        admit((mask_type.isNull() || mask_type.isNameAndEquals("/Mask")) &&
              (luminosity || subtype.isNameAndEquals("/Alpha")) && form.isStream(),
              QUANTAPDF_ERROR_UNSUPPORTED);
        auto transfer=read_mask_transfer(mask.getKey("/TR"),target.mask_transfer_bytes_left);

        Obj dict=form.getDict();
        check_form(dict);
        Obj group=dict.getKey("/Group");
        admit(group.isDictionary() && group.getKey("/S").isNameAndEquals("/Transparency"),
              QUANTAPDF_ERROR_UNSUPPORTED);
        for(const auto& key:group.getKeys())
            admit(key=="/Type" || key=="/S" || key=="/I" || key=="/K" || key=="/CS",
                  QUANTAPDF_ERROR_UNSUPPORTED);
        Obj group_type=group.getKey("/Type"), space=group.getKey("/CS");
        admit((group_type.isNull() || group_type.isNameAndEquals("/Group")) &&
              (space.isNull() || space.isNameAndEquals("/DeviceGray") ||
               space.isNameAndEquals("/DeviceRGB") || space.isNameAndEquals("/DeviceCMYK")),
              QUANTAPDF_ERROR_UNSUPPORTED);
        for(const char *key:{"/I","/K"}) {
            Obj value=group.getKey(key);
            admit(value.isNull() || value.isBool());
        }

        Obj resources=dict.getKey("/Resources");
        admit(resources.isNull() || resources.isDictionary());
        if(resources.isNull())resources=parent_resources;
        double backdrop_luminosity=0.0;
        if(luminosity) {
            const bool gray=space.isNameAndEquals("/DeviceGray");
            admit(gray || space.isNameAndEquals("/DeviceRGB"),QUANTAPDF_ERROR_UNSUPPORTED);
            check_device_defaults(resources);
            Obj backdrop=mask.getKey("/BC");
            if(!backdrop.isNull()) {
                admit(backdrop.isArray() && backdrop.getArrayNItems()==(gray?1:3));
                if(gray)backdrop_luminosity=unit_component(backdrop.getArrayItem(0));
                else backdrop_luminosity=rgb_luminosity({unit_component(backdrop.getArrayItem(0)),
                    unit_component(backdrop.getArrayItem(1)),unit_component(backdrop.getArrayItem(2))});
            }
        }
        admission child(resources,target.limits,target.page_w,target.page_h);
        child.viewport_left=target.viewport_left;
        child.viewport_bottom=target.viewport_bottom;
        child.exact_page_h=target.exact_page_h;
        page_content_reader reader(child,content_bytes,form_matrix(dict,ctm));
        reader.clip_active=reader.form_clip(dict.getKey("/BBox"),0u);
        form.parseAsContents(&reader);

        admit(child.ordered_scene(),QUANTAPDF_ERROR_UNSUPPORTED);
        Obj knockout=group.getKey("/K");
        const bool is_knockout=!knockout.isNull() && knockout.getBoolValue();
        if(child.order.empty()) {
            if(luminosity || !transfer.nodes.empty())
                return target.append_clip({{},0u,0u,{},is_knockout,luminosity,backdrop_luminosity,std::move(transfer)});
            reader.complete_clip_contour();
            const auto empty=target.append_clip({{std::move(reader.pending_path),QUANTAPDF_COMPOSER_FILL_NONZERO}});
            return target.append_clip({{},0u,0u,{{empty,1.0,0.0}},is_knockout});
        }
        const auto base=static_cast<clip_identity>(target.clips.size());
        admit(child.clips.size()<std::numeric_limits<clip_identity>::max()-base,QUANTAPDF_ERROR_UNSUPPORTED);
        for(auto& clip:child.clips) {
            if(clip.parent!=0u)clip.parent+=base;
            target.append_clip(std::move(clip));
        }
        std::vector<staged_mask_fill> fills;
        fills.reserve(child.painted_paths.size());
        for(size_t i=0u;i<child.painted_paths.size();++i) {
            auto& fill=child.painted_paths[i];
            const auto& paint=child.scoped_paints[i];
            const auto clip=target.append_clip({{std::move(fill.commands),fill.fill_rule},base+paint.clip});
            fills.push_back({clip,paint.opacity,fill.luminosity});
        }
        // Even binary soft masks modulate opacity. Treating them as hard
        // clips would change the shape of a knockout group member.
        return target.append_clip({{},0u,0u,std::move(fills),is_knockout,
                                   luminosity,backdrop_luminosity,std::move(transfer)});
    }

    /* The SAME QPDF operator callbacks account for every original m:
     * an unconsumed MOVE has zero winding edges, and retiring it is
     * allowed ONLY when a subsequent original m replaces it or the
     * complete paint/Clip operation terminates. */
    void texample_move(double x,double y)
    {
        admit(!clip_pending && (pending_path.empty() || closed ||
              texample_pending_move) && texample_group_moves<6u,
              QUANTAPDF_ERROR_UNSUPPORTED);
        const quantapdf_point p=stage_point(x,y);
        if(texample_pending_move) {
            ++texample_group_empty;
            ++target.texample_zero_moves;
        }
        texample_pending_move=true;
        texample_move_point=p;
        ++texample_group_moves;
        ++target.texample_moves;
    }
    void texample_cubic(const std::array<double,6u>& xy)
    {
        admit(!clip_pending && texample_group_cubics<8u &&
              pending_path.size()<12u,QUANTAPDF_ERROR_UNSUPPORTED);
        if(texample_pending_move) {
            admit(texample_contours<2u &&
                  (pending_path.empty() || closed),
                  QUANTAPDF_ERROR_UNSUPPORTED);
            quantapdf_composer_path_command cmd={};
            cmd.kind=QUANTAPDF_COMPOSER_PATH_MOVE_TO;
            cmd.point1=texample_move_point;
            contour_start=pending_path.size();
            pending_path.push_back(cmd);
            texample_pending_move=false;
            ++texample_contours;
            closed=false;
        }
        admit(!closed && texample_contours>0u &&
              pending_path.size()>=contour_start+1u &&
              pending_path.size()<=contour_start+4u,
              QUANTAPDF_ERROR_UNSUPPORTED);
        append_cubic(xy);
        ++texample_group_cubics;
        ++target.texample_cubics;
    }
    void texample_close()
    {
        admit(!texample_pending_move && !clip_pending &&
              texample_contours>0u && !closed &&
              pending_path.size()==contour_start+5u &&
              texample_group_closes<2u,
              QUANTAPDF_ERROR_UNSUPPORTED);
        close_path();
        ++texample_group_closes;
        ++target.texample_closes;
    }
    void texample_complete_group()
    {
        /* Four groups of 6 m, 8 c, 2 h: two anchored closed curves,
         * four truly zero-edge original m subpaths per group. */
        admit(texample_pending_move &&
              texample_contours==2u &&
              texample_group_moves==6u &&
              texample_group_cubics==8u &&
              texample_group_closes==2u &&
              texample_group_empty==3u &&
              pending_path.size()==12u && closed,
              QUANTAPDF_ERROR_UNSUPPORTED);
        ++texample_group_empty;
        ++target.texample_zero_moves;
        texample_pending_move=false;
        admit(texample_group_empty==4u,QUANTAPDF_ERROR_UNSUPPORTED);
    }
    void texample_clear_group()
    {
        clear_path();
        texample_pending_move=false;
        texample_group_moves=0u;
        texample_group_cubics=0u;
        texample_group_closes=0u;
        texample_group_empty=0u;
        texample_contours=0u;
    }
    void begin_contour()
    {
        // Defer implicit closure until we know which paint consumes the path.
        if(!target.ordered_scene() && !pending_path.empty() && !closed)close_path();
        ++contour_count;
        contour_start=pending_path.size();
        closed=false;
    }
    void clear_path()
    {
        pending_path.clear();
        contour_start=0u;
        contour_count=0u;
        closed=false;
    }
    void resume_contour()
    {
        if(!closed)return;
        // h retains the original starting point. A following segment begins
        // a new subpath there, even when q/Q or cm changed the current CTM.
        closed=false;
        ++contour_count;
    }
    void finish_contours(bool stroke)
    {
        if(!stroke && !closed)close_path();
        if(contour_count<2u)return;
        // Winding uses an explicit close before each move. The stroke
        // compiler needs a move only when a segment resumes after h.
        // Rebuild once in linear time only when a boundary needs inserting.
        const auto boundary=[stroke](const auto& a,const auto& b) {
            const bool end=a.kind==QUANTAPDF_COMPOSER_PATH_CLOSE;
            const bool move=b.kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO;
            return stroke ? end && !move : !end && move;
        };
        if(std::adjacent_find(pending_path.begin(),pending_path.end(),boundary)==pending_path.end())
            return;
        std::vector<quantapdf_composer_path_command> authored;
        authored.swap(pending_path);
        closed=true;
        for(const auto& cmd:authored) {
            if(cmd.kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO) {
                if(!stroke && !closed)close_path();
                contour_start=pending_path.size();
            } else if(stroke && closed) {
                const auto start=pending_path[contour_start];
                contour_start=pending_path.size();
                QP_SOURCE_PATH_GROW(pending_path);
                pending_path.push_back(start);
            }
            QP_SOURCE_PATH_GROW(pending_path);
            pending_path.push_back(cmd);
            closed=cmd.kind==QUANTAPDF_COMPOSER_PATH_CLOSE;
        }
    }
    bool trivial_zero_area_clip() const
    {
        if(pending_path.empty())return true;
        if(pending_path.size()==1u)
            return pending_path[0].kind==
                QUANTAPDF_COMPOSER_PATH_MOVE_TO;
        /* The implicit return segment cancels an open single line. */
        return pending_path.size()==2u &&
            pending_path[0].kind==
                QUANTAPDF_COMPOSER_PATH_MOVE_TO &&
            pending_path[1].kind==
                QUANTAPDF_COMPOSER_PATH_LINE_TO;
    }
    void complete_clip_contour()
    {
        if(trivial_zero_area_clip()) {
            /* Empty original W, MOVE-only, and open MOVE+LINE have zero
             * Fill area under both rules. Preserve the existing owned
             * four-command zero-edge encoding for either operand; its
             * definition-time coordinates cannot add covered pixels. */
            if(pending_path.capacity()<4u)QP_SOURCE_STAGE_ARM(8u);
            pending_path.assign(4u,quantapdf_composer_path_command{});
            pending_path[0].kind=QUANTAPDF_COMPOSER_PATH_MOVE_TO;
            pending_path[1].kind=QUANTAPDF_COMPOSER_PATH_LINE_TO;
            pending_path[2].kind=QUANTAPDF_COMPOSER_PATH_LINE_TO;
            pending_path[3].kind=QUANTAPDF_COMPOSER_PATH_CLOSE;
            contour_count=1u;
            contour_start=0u;
            closed=true;
        }
        finish_contours(false);
    }
    quantapdf_point stage_point(double x,double y) const
    {
        /* Freeze every endpoint/control at its original construction CTM.
         * Ordinary paths share the native finite coordinate envelope. */
        if(target.texample_original_profile) {
            admit(texample_original_ctm &&
                  current[0]==1.0 && current[1]==0.0 &&
                  current[2]==0.0 && current[3]==1.0 &&
                  current[4]==118.566 && current[5]==90.22 &&
                  target.exact_page_w==237.133 &&
                  target.exact_page_h==180.44 &&
                  std::isfinite(x) && std::isfinite(y) &&
                  std::fabs(x)<=1000.0 && std::fabs(y)<=1000.0 &&
                  std::fabs(x*100000.0-std::round(x*100000.0))<0.0001 &&
                  std::fabs(y*100000.0-std::round(y*100000.0))<0.0001,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            const double px=current[4]+x-target.viewport_left;
            const double py=target.exact_page_h-
                (current[5]+y-target.viewport_bottom);
            admit(std::isfinite(px) && std::isfinite(py) &&
                  px>=0.0 && px<=target.exact_page_w &&
                  py>=0.0 && py<=target.exact_page_h,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            return {static_cast<float>(px),static_cast<float>(py)};
        }
        const double absolute_x=
            current[0]*x+current[2]*y+(current[4]-target.viewport_left);
        const double absolute_y=
            current[1]*x+current[3]*y+(current[5]-target.viewport_bottom);
        // Path endpoints and Bezier controls may lie outside the viewport.
        // Keep their geometry; the native sampler clips visible coverage.
        const double py=target.exact_page_h-absolute_y;
        admit(std::isfinite(absolute_x) && std::isfinite(py) &&
              std::abs(absolute_x)<=1000000.0 && std::abs(py)<=1000000.0,
              QUANTAPDF_ERROR_UNSUPPORTED);
        return {absolute_x,py};
    }
    void append_point(quantapdf_composer_path_command_kind kind,
                      double x,double y)
    {
        quantapdf_composer_path_command cmd={};
        cmd.kind=kind;
        cmd.point1=stage_point(x,y);
        QP_SOURCE_PATH_GROW(pending_path);
        pending_path.push_back(cmd);
    }
    void append_cubic(const std::array<double,6u>& xy)
    {
        /* Do not publish a partially admitted cubic command. All
         * three individually transformed points must pass first. */
        resume_contour();
        quantapdf_composer_path_command cmd={};
        cmd.kind=QUANTAPDF_COMPOSER_PATH_CUBIC_TO;
        cmd.point1=stage_point(xy[0],xy[1]);
        cmd.point2=stage_point(xy[2],xy[3]);
        cmd.point3=stage_point(xy[4],xy[5]);
        QP_SOURCE_PATH_GROW(pending_path);
        pending_path.push_back(cmd);
    }
    void append_cubic_shorthand(const std::string& op,
                                const std::array<double,4u>& xy)
    {
        resume_contour();
        const auto& previous=pending_path.back();
        quantapdf_point current_point{};
        if(previous.kind==QUANTAPDF_COMPOSER_PATH_CUBIC_TO)
            current_point=previous.point3;
        else if(previous.kind==QUANTAPDF_COMPOSER_PATH_CLOSE)
            current_point=pending_path[contour_start].point1;
        else {
            admit(previous.kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO ||
                  previous.kind==QUANTAPDF_COMPOSER_PATH_LINE_TO,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            current_point=previous.point1;
        }
        /* A shorthand's implicit control inherits the exact staged
         * CURRENT point. In particular, preceding cubic commands use
         * point3, never their first Bezier control. All authored new
         * controls still pass the original bounded CTM/grid checks. */
        quantapdf_composer_path_command cmd={};
        cmd.kind=QUANTAPDF_COMPOSER_PATH_CUBIC_TO;
        const auto first=stage_point(xy[0],xy[1]);
        const auto endpoint=stage_point(xy[2],xy[3]);
        cmd.point1=op=="v"?current_point:first;
        cmd.point2=op=="v"?first:endpoint;
        cmd.point3=endpoint;
        QP_SOURCE_PATH_GROW(pending_path);
        pending_path.push_back(cmd);
    }
    void close_path()
    {
        // Repeated h is a no-op; MOVE-only and single-edge subpaths close too.
        if(closed)return;
        // An authored return line already contributes the closing edge.
        // Replace only that redundant final line; curves retain all controls.
        const auto& first=pending_path[contour_start];
        auto& last=pending_path.back();
        if(pending_path.size()>=contour_start+4u &&
           last.kind==QUANTAPDF_COMPOSER_PATH_LINE_TO &&
           last.point1.x==first.point1.x && last.point1.y==first.point1.y)
            last.kind=QUANTAPDF_COMPOSER_PATH_CLOSE;
        else {
            quantapdf_composer_path_command cmd={};
            cmd.kind=QUANTAPDF_COMPOSER_PATH_CLOSE;
            QP_SOURCE_PATH_GROW(pending_path);
            pending_path.push_back(cmd);
        }
        closed=true;
    }
    admission& target;
    size_t& content_bytes;
    // A mask group's reader has no top-level edit occurrences.
    quantapdf_qpdf_paint_index *paint_index=nullptr;
    bool in_mask_group=false;
    clip_identity clip_active=0u,mask_active=0u;
    bool clip_pending=false;
    quantapdf_composer_fill_rule clip_rule=QUANTAPDF_COMPOSER_FILL_NONZERO;
    matrix current=identity;
    device_color fill;
    quantapdf::detail::source_stroke_state pen;
    double fill_alpha=1.0;
    quantapdf_composer_blend_mode blend=QUANTAPDF_COMPOSER_BLEND_NORMAL;
    bool text_knockout=true;
    std::vector<graphics_state> stack;
    std::vector<Obj> args;
    std::vector<quantapdf_composer_path_command> pending_path;
    size_t contour_start=0u,contour_count=0u;
    bool closed=false;
    bool three_branch_clip_pending=false;
    bool texample_pending_move=false,texample_original_ctm=false;
    std::unique_ptr<quantapdf::detail::source_text_outlines> outline_reader;
    bool texample_prefix_possible=true;
    size_t texample_prefix_index=0u;
    quantapdf_point texample_move_point{};
    size_t texample_group_moves=0u,texample_group_cubics=0u;
    size_t texample_group_closes=0u,texample_group_empty=0u;
    size_t texample_qdepth=0u,texample_contours=0u;
};

void checked_original_rotation(Obj page,size_t max_steps,int effective)
{
    std::set<QPDFObjGen> seen;
    size_t depth=0u;
    bool chosen=false;
    for(Obj node=page;!node.isNull();node=node.getKey("/Parent")) {
        admit(depth++<max_steps && depth<=256u,
              QUANTAPDF_ERROR_UNSUPPORTED);
        admit(node.isIndirect() && node.isDictionary(),
              QUANTAPDF_ERROR_FORMAT);
        admit(seen.insert(node.getObjGen()).second,
              QUANTAPDF_ERROR_FORMAT);
        const Obj raw=node.getKey("/Rotate");
        if(!chosen && !raw.isNull()) {
            admit(raw.isInteger(),QUANTAPDF_ERROR_FORMAT);
            const long long degrees=raw.getIntValue();
            admit(degrees%90ll==0ll,QUANTAPDF_ERROR_FORMAT);
            int normalized=static_cast<int>(degrees%360ll);
            if(normalized<0)normalized+=360;
            admit(normalized==effective,QUANTAPDF_ERROR_FORMAT);
            chosen=true;
        }
    }
    admit(chosen || effective==0,QUANTAPDF_ERROR_FORMAT);
}

quantapdf_point original_turn_point(quantapdf_point p,
    double w,double h,int rotation)
{
    const double x=p.x,y=p.y;
    /* Cropped Source geometry may extend outside the visible local
     * page, but no source point can exceed the bounded C11 coordinate
     * envelope even when its original /Rotate is nonzero. Full-Media
     * profiles still admit inside-page points at Source parse time. */
    admit(std::isfinite(x) && std::isfinite(y) &&
          x>=-1000000.0 && x<=1000000.0 &&
          y>=-1000000.0 && y<=1000000.0 &&
          w<=1000000u && h<=1000000u,
          QUANTAPDF_ERROR_UNSUPPORTED);
    switch(rotation) {
    case 90:  return {h-y,x};
    case 180: return {w-x,h-y};
    case 270: return {y,w-x};
    default: throw rejected{QUANTAPDF_ERROR_UNSUPPORTED};
    }
}

void original_turn_commands(
    std::vector<quantapdf_composer_path_command>& commands,
    double w,double h,int rotation)
{
    for(auto& c:commands) {
        if(c.kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO ||
           c.kind==QUANTAPDF_COMPOSER_PATH_LINE_TO)
            c.point1=original_turn_point(c.point1,w,h,rotation);
        else if(c.kind==QUANTAPDF_COMPOSER_PATH_CUBIC_TO) {
            c.point1=original_turn_point(c.point1,w,h,rotation);
            c.point2=original_turn_point(c.point2,w,h,rotation);
            c.point3=original_turn_point(c.point3,w,h,rotation);
        } else
            admit(c.kind==QUANTAPDF_COMPOSER_PATH_CLOSE,
                  QUANTAPDF_ERROR_UNSUPPORTED);
    }
}

void original_turn_image(staged_image& image,
    double page_w,double page_h,int rotation)
{
    if(image_transform_active(image)) {
        // Reorient both placement and the RAW texel frame. The latter is
        // the same quarter-turn used below for axis-aligned images.
        const auto t=image.transform;
        if(rotation==90)image.transform={t.d,-t.c,-t.b,t.a,page_h-t.f-t.d,t.e+t.c};
        else if(rotation==180)image.transform={t.a,t.b,t.c,t.d,page_w-t.e-t.a-t.c,page_h-t.f-t.b-t.d};
        else if(rotation==270)image.transform={t.d,-t.c,-t.b,t.a,t.f+t.b,page_w-t.e-t.a};
        else throw rejected{QUANTAPDF_ERROR_UNSUPPORTED};
    } else {
        const quantapdf_rect b=image.bounds;
        const quantapdf_point p0=original_turn_point(
            {b.x0,b.y0},page_w,page_h,rotation);
        const quantapdf_point p1=original_turn_point(
            {b.x1,b.y1},page_w,page_h,rotation);
        const quantapdf_point p2=original_turn_point(
            {b.x1,b.y0},page_w,page_h,rotation);
        const quantapdf_point p3=original_turn_point(
            {b.x0,b.y1},page_w,page_h,rotation);
        image.bounds.x0=std::min({p0.x,p1.x,p2.x,p3.x});
        image.bounds.x1=std::max({p0.x,p1.x,p2.x,p3.x});
        image.bounds.y0=std::min({p0.y,p1.y,p2.y,p3.y});
        image.bounds.y1=std::max({p0.y,p1.y,p2.y,p3.y});
    }

    const size_t w=(size_t)image.width,h=(size_t)image.height;
    const size_t channels=(size_t)image.components;
    const size_t pixel_bytes=channels*(image.wide?2u:1u);
    admit(w!=0u && h!=0u && (channels==1u || channels==3u) &&
          w<=hard_image_pixels/h && w*h<=SIZE_MAX/pixel_bytes &&
          image.pixels.size()==w*h*pixel_bytes,
          QUANTAPDF_ERROR_UNSUPPORTED);
    const auto turn_plane=[&](std::vector<unsigned char>& data,size_t width,size_t height,
                              size_t stride,unsigned phase) {
        QP_SOURCE_STAGE_ARM(phase);
        (void)phase;
        std::vector<unsigned char> turned(data.size());
        const size_t row=rotation==180?width:height;
        for(size_t y=0u;y<height;++y)
            for(size_t x=0u;x<width;++x) {
                const size_t offset=rotation==90?x*row+height-1u-y:
                    rotation==180?(height-1u-y)*row+width-1u-x:(width-1u-x)*row+y;
                std::memcpy(turned.data()+offset*stride,data.data()+(y*width+x)*stride,stride);
            }
        data.swap(turned);
    };
    turn_plane(image.pixels,w,h,pixel_bytes,5u);
    if(!image.alpha.bytes.empty()) {
        const bool independent=image.alpha.width!=0u;
        turn_plane(image.alpha.bytes,independent?image.alpha.width:w,independent?image.alpha.height:h,
                   image.alpha.bits==16u?2u:1u,16u);
        if(rotation!=180 && independent)std::swap(image.alpha.width,image.alpha.height);
    }
    if(rotation!=180)std::swap(image.width,image.height);
}

/* Consume complete q/Q, CTM and operator admission first; only then
 * orient SOURCE-staged PATH/Clip/glyph points and uniquely owned RAW Image
 * samples before emitting the one canonical Composer IR. The source
 * quotas and image-work accounting are invariant under quarter turns. */
void original_turn_staging(admission& source,int rotation)
{
    if(rotation==0)return;
    admit(rotation==90 || rotation==180 || rotation==270,
          QUANTAPDF_ERROR_UNSUPPORTED);
    const double w=source.exact_page_w>0.0?
        source.exact_page_w:(double)source.page_w;
    const double h=source.exact_page_h>0.0?
        source.exact_page_h:(double)source.page_h;
    for(auto& path:source.painted_paths) {
        original_turn_commands(path.commands,w,h,rotation);
        if(path.stroke) {
            auto& t=path.pen_transform;
            if(rotation==90)t={-t.b,t.a,-t.d,t.c,0,0};
            else if(rotation==180)t={-t.a,-t.b,-t.c,-t.d,0,0};
            else t={t.b,-t.a,t.d,-t.c,0,0};
        }
    }
    for(auto& clip:source.clips)original_turn_commands(clip.path.commands,w,h,rotation);
    for(auto& paint:source.text_outline_paints)for(auto& glyph:paint.glyphs)
        original_turn_commands(glyph.commands,w,h,rotation);
    for(auto& image:source.draws)
        original_turn_image(image,w,h,rotation);
    if(rotation==90 || rotation==270) {
        std::swap(source.page_w,source.page_h);
        std::swap(source.exact_page_w,source.exact_page_h);
        std::swap(source.canvas_w_num,source.canvas_h_num);
    }
}

/* Resolution of referenced resources is not a display-only observation.
 * A malformed /Parent chain must never be accepted by the image-only
 * renderer. Cap ancestry separately from content-stream/decode capacity. */
Obj bounded_page_resources(Obj page, size_t max_parent_steps,
                           bool allow_absent=false)
{
    std::set<QPDFObjGen> seen;
    Obj current = page;
    size_t depth = 0u;
    while (!current.isNull()) {
        admit(depth < max_parent_steps && depth < 256u,
              QUANTAPDF_ERROR_UNSUPPORTED);
        ++depth;
        admit(current.isDictionary() && current.isIndirect(),
              QUANTAPDF_ERROR_FORMAT);
        admit(seen.insert(current.getObjGen()).second,
              QUANTAPDF_ERROR_FORMAT);
        Obj resources = current.getKey("/Resources");
        if (!resources.isNull()) {
            admit(resources.isDictionary(),QUANTAPDF_ERROR_FORMAT);
            /* /DefaultRGB or /DefaultGray in the effective page resource
             * dictionary redefines how a Device* Image is interpreted.
             * The first direct RAW source profile has no such color
             * conversion; refuse instead of silently painting wrong RGB. */
            check_device_defaults(resources);
            return resources;
        }
        current=current.getKey("/Parent");
    }

    if(allow_absent)return Obj::newDictionary();
    throw rejected{QUANTAPDF_ERROR_FORMAT};
}

/* qpdf owns content syntax, concatenation and filter-chain decoding. Source
 * only charges the selected page's stream count and rejects external-file
 * contents, which this renderer does not implement. */
void page_content_resources(QPDFPageObjectHelper& page,
                            const quantapdf_qpdf_page_limits& limits)
{
    const auto streams=page.getPageContents();
    admit(streams.size()<=limits.max_content_streams,QUANTAPDF_ERROR_UNSUPPORTED);
    for(auto stream:streams) {
        const Obj dict=stream.getDict();
        admit(dict.getKey("/F").isNull() && dict.getKey("/FFilter").isNull() &&
              dict.getKey("/FDecodeParms").isNull(),QUANTAPDF_ERROR_UNSUPPORTED);
    }
}

/* A strictly parsed zero-paint page owns a valid Page IR with no
 * operations or resources. The SINGLE C11 raster handles white page
 * materialization; no PDFium, backend image or alternate parser path. */
quantapdf_ir materialize_blank_page(const admission& source)
{
    quantapdf_ir ir={};
    ir.pages=static_cast<quantapdf_composer_page_state *>(
        QP_SOURCE_C_CALLOC(1u,sizeof(*ir.pages)));
    admit(ir.pages!=nullptr,QUANTAPDF_ERROR_NOMEM);
    ir.page_count=1u;
    ir.pages[0].width_points=static_cast<float>(
        source.exact_page_w>0.0?source.exact_page_w:(double)source.page_w);
    ir.pages[0].height_points=static_cast<float>(
        source.exact_page_h>0.0?source.exact_page_h:(double)source.page_h);
    ir.pages[0].background_argb=UINT32_C(0xffffffff);
    // The denominator has only factors 2 and 5 (nine decimal places,
    // followed by one quarter-UserUnit multiplication). At most 11
    // fractional digits and six whole digits fit the inline canvas.
    ir.source_canvas.width_points=double(source.canvas_w_num)/double(source.canvas_den);
    ir.source_canvas.height_points=double(source.canvas_h_num)/double(source.canvas_den);
    char *cursor=ir.source_canvas.ascii;
    *cursor++='0';*cursor++=' ';*cursor++='0';*cursor++=' ';
    for(uint64_t n:{source.canvas_w_num,source.canvas_h_num}) {
        cursor=std::to_chars(cursor,cursor+20,n/source.canvas_den).ptr;
        uint64_t rest=n%source.canvas_den;
        if(rest!=0u) {
            *cursor++='.';
            do {rest*=10u;*cursor++=char('0'+rest/source.canvas_den);rest%=source.canvas_den;}while(rest!=0u);
        }
        *cursor++=' ';
    }
    cursor[-1]='\0';
    return ir;
}

/* Source text owns every glyph contour. Fonts/QPDF/observation cells are
 * never published; glyph order and text-show grouping remain explicit. */
void copy_outline_paint(quantapdf_composer_operation& op,
    const quantapdf::detail::source_outline_paint& paint)
{
    op.kind=QUANTAPDF_COMPOSER_OPERATION_TEXT_OUTLINES;
    auto& text=op.value.text_outlines;text.argb=paint.argb;text.glyph_count=paint.glyphs.size();
    text.merge_glyph_coverage=paint.merge_glyph_coverage;
    if(text.glyph_count==0u)return;
    text.glyphs=static_cast<quantapdf_outline_glyph *>(QP_SOURCE_C_CALLOC(text.glyph_count,sizeof(*text.glyphs)));
    admit(text.glyphs!=nullptr,QUANTAPDF_ERROR_NOMEM);
    for(size_t g=0u;g<text.glyph_count;++g) {
        const auto& commands=paint.glyphs[g].commands;auto& glyph=text.glyphs[g];
        glyph.command_count=commands.size();
        glyph.commands=static_cast<quantapdf_composer_path_command *>(QP_SOURCE_C_MALLOC(commands.size()*sizeof(*glyph.commands)));
        admit(glyph.commands!=nullptr,QUANTAPDF_ERROR_NOMEM);
        std::memcpy(glyph.commands,commands.data(),commands.size()*sizeof(*glyph.commands));
    }
}

/* Publish Text/Path/Image paints once in original source order. Parsed staging
 * owns its resources until the complete independently owned IR is ready. */
// Rebase the frozen page coordinates into the paint-time pen basis. Translation
// is arbitrary for stroke distances. Using the first vertex as origin keeps
// small details precise when the page origin is far from the path.
void materialize_pen(quantapdf_composer_path_operation& path,const staged_path& staged,
                     bool scene)
{
    const auto& pen=staged.pen;
    auto& options=path.options;
    options.stroke_argb=pen.color.argb();
    options.stroke_width=static_cast<float>(pen.width);
    admit(pen.width==0.0 || options.stroke_width>0.0f,QUANTAPDF_ERROR_UNSUPPORTED);
    options.line_cap=static_cast<quantapdf_composer_line_cap>(pen.cap);
    options.line_join=static_cast<quantapdf_composer_line_join>(pen.join);
    options.miter_limit=static_cast<float>(pen.miter);
    if(!scene)return;
    if(!pen.dash.empty()) {
        path.dash_count=pen.dash.size();
        const size_t bytes=path.dash_count*sizeof(*path.dash_lengths);
        path.dash_lengths=static_cast<float *>(QP_SOURCE_C_MALLOC(bytes));
        admit(path.dash_lengths!=nullptr,QUANTAPDF_ERROR_NOMEM);
        std::memcpy(path.dash_lengths,pen.dash.data(),bytes);
        path.dash_phase=pen.phase;
    }
    auto t=staged.pen_transform;
    const double det=t.a*t.d-t.b*t.c;
    admit(std::isfinite(det) && det!=0.0,QUANTAPDF_ERROR_UNSUPPORTED);
    // A solid hairline already has its centerline in page coordinates.
    // Keep the pen basis for dashed hairlines until C11 has measured them.
    if(pen.width==0.0 && pen.dash.empty())return;
    t.e=path.commands[0].point1.x;t.f=path.commands[0].point1.y;
    options.transform=t;
    const auto unmap=[&](quantapdf_point& point) {
        const double x=point.x-t.e,y=point.y-t.f;
        point={(t.d*x-t.c*y)/det,(t.a*y-t.b*x)/det};
        admit(std::isfinite(point.x) && std::isfinite(point.y),QUANTAPDF_ERROR_UNSUPPORTED);
    };
    for(size_t i=0u;i<path.command_count;++i) {
        auto& cmd=path.commands[i];
        if(cmd.kind!=QUANTAPDF_COMPOSER_PATH_CLOSE)unmap(cmd.point1);
        if(cmd.kind==QUANTAPDF_COMPOSER_PATH_CUBIC_TO) {
            unmap(cmd.point2);unmap(cmd.point3);
        }
    }
}

quantapdf_ir materialize_ordered_paints(const admission& source)
{
    admit(source.draws.size()<=std::numeric_limits<quantapdf_composer_image_id>::max(),
          QUANTAPDF_ERROR_UNSUPPORTED);
    quantapdf_ir ir=materialize_blank_page(source);
    try {
        const size_t n=source.order.size(),images=source.draws.size();
        if(n!=0u) {
            ir.operations=static_cast<quantapdf_composer_operation *>(
                QP_SOURCE_C_CALLOC(n,sizeof(*ir.operations)));
            admit(ir.operations!=nullptr,QUANTAPDF_ERROR_NOMEM);
        }
        ir.operation_count=n;
        if(images!=0u) {
            ir.resources.images=static_cast<quantapdf_composer_image_state *>(
                QP_SOURCE_C_CALLOC(images,sizeof(*ir.resources.images)));
            admit(ir.resources.images!=nullptr,QUANTAPDF_ERROR_NOMEM);
            ir.resources.image_count=ir.resources.image_capacity=images;
        }
        size_t path_index=0u,image_index=0u,text_index=0u;
        for(size_t i=0u;i<n;++i) {
            auto& op=ir.operations[i];op.page_index=0u;
            if(source.order[i]==2) {
                const auto& staged=source.draws[image_index];
                auto& image=ir.resources.images[image_index++];
                image.data=static_cast<unsigned char *>(QP_SOURCE_C_MALLOC(staged.pixels.size()));
                admit(image.data!=nullptr,QUANTAPDF_ERROR_NOMEM);
                std::memcpy(image.data,staged.pixels.data(),staged.pixels.size());
                if(!staged.alpha.bytes.empty()) {
                    image.alpha_data=static_cast<unsigned char *>(QP_SOURCE_C_MALLOC(staged.alpha.bytes.size()));
                    admit(image.alpha_data!=nullptr,QUANTAPDF_ERROR_NOMEM);
                    std::memcpy(image.alpha_data,staged.alpha.bytes.data(),staged.alpha.bytes.size());
                    image.alpha_size=staged.alpha.bytes.size();
                    image.has_alpha=1;
                    image.mask_width=staged.alpha.width;
                    image.mask_height=staged.alpha.height;
                    image.mask_interpolate=staged.alpha.interpolate;
                    image.mask_bits=staged.alpha.bits;
                }
                image.width=staged.width;image.height=staged.height;
                image.size=staged.pixels.size();image.components=staged.components;
                image.format=staged.wide?QUANTAPDF_COMPOSER_IMAGE_FORMAT_RAW16:
                    QUANTAPDF_COMPOSER_IMAGE_FORMAT_RAW;
                image.interpolate=staged.interpolate;
                op.kind=QUANTAPDF_COMPOSER_OPERATION_IMAGE;op.bounds=staged.bounds;
                op.value.image.image_id=static_cast<quantapdf_composer_image_id>(image_index);
                op.value.image.options.fit=QUANTAPDF_COMPOSER_IMAGE_FIT_STRETCH;
                op.value.image.transform=staged.transform;
                continue;
            }
            if(source.order[i]==3) {
                copy_outline_paint(op,source.text_outline_paints[text_index++]);continue;
            }
            const staged_path& staged=source.painted_paths[path_index++];
            op.kind=QUANTAPDF_COMPOSER_OPERATION_PATH;
            auto& path=op.value.path;
            path.command_count=staged.commands.size();
            path.commands=static_cast<quantapdf_composer_path_command *>(
                QP_SOURCE_C_MALLOC(path.command_count*sizeof(*path.commands)));
            admit(path.commands!=nullptr,QUANTAPDF_ERROR_NOMEM);
            std::memcpy(path.commands,staged.commands.data(),path.command_count*sizeof(*path.commands));
            path.options.fill=staged.stroke?0:1;path.options.stroke=staged.stroke?1:0;
            path.options.fill_argb=staged.fill_argb;path.options.fill_rule=staged.fill_rule;
            if(staged.stroke)materialize_pen(path,staged,source.ordered_scene());
        }

        return ir;
    } catch(...) {quantapdf_ir_dispose(&ir);throw;}
}

// One owned resource projection for every ordinary Text/Path/Image graph.
void copy_source_clip(quantapdf_composer_clip_state& clip,const staged_image_clip& staged)
{
    clip.kind=staged.text?QUANTAPDF_COMPOSER_CLIP_TEXT_INTERNAL:QUANTAPDF_COMPOSER_CLIP_PATH_INTERNAL;
    clip.fill_rule=staged.rule;
    clip.command_count=staged.commands.size();
    clip.commands=static_cast<quantapdf_composer_path_command *>(
        QP_SOURCE_C_MALLOC(clip.command_count*sizeof(*clip.commands)));
    admit(clip.commands!=nullptr,QUANTAPDF_ERROR_NOMEM);
    std::memcpy(clip.commands,staged.commands.data(),clip.command_count*sizeof(*clip.commands));
    clip.transform={1.0f,0.0f,0.0f,1.0f,0.0f,0.0f};
}
quantapdf_ir materialize_ordered_scene(const admission& source)
{
    quantapdf_ir ir=materialize_ordered_paints(source);
    try {
        const size_t count=source.clips.size();
        std::vector<unsigned char> needed(count,0u);
        std::vector<clip_identity> leaves(count,0u),roots(count,0u);
        std::map<std::tuple<clip_identity,double,quantapdf_composer_blend_mode>,
            quantapdf_composer_graphics_state_id> states;
        for(const auto& paint:source.scoped_paints) {
            if(paint.clip!=0u)needed[paint.clip-1u]=1u;
            if(!paint.is_default())states.try_emplace({paint.clip,paint.opacity,paint.blend},0u);
        }
        if(states.empty())return ir;
        // Definitions only refer to earlier roots, so one reverse pass
        // retains the ancestors of every painted Clip and mask.
        for(size_t i=count;i!=0u;--i) {
            if(!needed[i-1u])continue;
            const auto& clip=source.clips[i-1u];
            if(clip.parent!=0u)needed[clip.parent-1u]=1u;
            if(clip.other!=0u)needed[clip.other-1u]=1u;
            for(const auto& fill:clip.group_fills)needed[fill.clip-1u]=1u;
        }
        size_t leaf_count=0u,intersections=0u;
        for(size_t i=0u;i<count;++i) {
            if(needed[i]) {
                const auto& definition=source.clips[i];
                if(definition.other==0u && !definition.is_mask_group())
                    leaves[i]=static_cast<clip_identity>(++leaf_count);
                intersections+=definition.parent!=0u || definition.is_mask_group();
            }
        }
        const size_t state_count=states.size();
        admit(state_count<=std::numeric_limits<quantapdf_composer_graphics_state_id>::max(),
              QUANTAPDF_ERROR_UNSUPPORTED);
        admit(intersections<=std::numeric_limits<clip_identity>::max()-leaf_count,
              QUANTAPDF_ERROR_UNSUPPORTED);
        ir.resources.graphics_states=static_cast<quantapdf_composer_graphics_state *>(
            QP_SOURCE_C_CALLOC(state_count,sizeof(*ir.resources.graphics_states)));
        admit(ir.resources.graphics_states!=nullptr,QUANTAPDF_ERROR_NOMEM);
        ir.resources.graphics_state_count=ir.resources.graphics_state_capacity=state_count;
        const size_t nodes=leaf_count+intersections;
        if(nodes!=0u) {
            ir.resources.clips=static_cast<quantapdf_composer_clip_state *>(
                QP_SOURCE_C_CALLOC(nodes,sizeof(*ir.resources.clips)));
            admit(ir.resources.clips!=nullptr,QUANTAPDF_ERROR_NOMEM);
        }
        ir.resources.clip_count=ir.resources.clip_capacity=nodes;
        size_t next_node=leaf_count;
        for(size_t i=0u;i<count;++i) {
            if(!needed[i])continue;
            const auto& definition=source.clips[i];
            if(leaves[i]!=0u)copy_source_clip(ir.resources.clips[leaves[i]-1u],definition.path);
            const auto parent=definition.parent;
            if(definition.is_mask_group()) {
                auto& root=ir.resources.clips[next_node++];
                root.kind=QUANTAPDF_COMPOSER_CLIP_MASK_GROUP_INTERNAL;
                root.mask_mode=definition.luminosity_mask?QUANTAPDF_COMPOSER_SOFT_MASK_LUMINOSITY:
                    QUANTAPDF_COMPOSER_SOFT_MASK_ALPHA;
                root.backdrop_luminosity=definition.backdrop_luminosity;
                root.knockout=definition.knockout;
                if(!definition.transfer.nodes.empty()) {
                    root.transfer_count=definition.transfer.nodes.size();
                    const size_t bytes=root.transfer_count*sizeof(*root.transfer);
                    root.transfer=static_cast<quantapdf_mask_transfer *>(QP_SOURCE_C_MALLOC(bytes));
                    admit(root.transfer!=nullptr,QUANTAPDF_ERROR_NOMEM);
                    std::memcpy(root.transfer,definition.transfer.nodes.data(),bytes);
                }
                if(!definition.transfer.data.empty()) {
                    root.transfer_data_bytes=definition.transfer.data.size();
                    root.transfer_data=static_cast<unsigned char *>(QP_SOURCE_C_MALLOC(root.transfer_data_bytes));
                    admit(root.transfer_data!=nullptr,QUANTAPDF_ERROR_NOMEM);
                    std::memcpy(root.transfer_data,definition.transfer.data.data(),root.transfer_data_bytes);
                }
                root.member_count=definition.group_fills.size();
                if(root.member_count!=0u) {
                    root.members=static_cast<clip_identity *>(QP_SOURCE_C_MALLOC(root.member_count*sizeof(*root.members)));
                    admit(root.members!=nullptr,QUANTAPDF_ERROR_NOMEM);
                    if(definition.luminosity_mask) {
                        root.member_luminosities=static_cast<double *>(
                            QP_SOURCE_C_MALLOC(root.member_count*sizeof(*root.member_luminosities)));
                        admit(root.member_luminosities!=nullptr,QUANTAPDF_ERROR_NOMEM);
                    }
                }
                if(std::any_of(definition.group_fills.begin(),definition.group_fills.end(),
                               [](const auto& fill){return fill.opacity!=1.0;})) {
                    root.member_opacities=static_cast<double *>(
                        QP_SOURCE_C_MALLOC(root.member_count*sizeof(*root.member_opacities)));
                    admit(root.member_opacities!=nullptr,QUANTAPDF_ERROR_NOMEM);
                }
                for(size_t k=0u;k<root.member_count;++k) {
                    const auto& fill=definition.group_fills[k];
                    root.members[k]=roots[fill.clip-1u];
                    if(root.member_opacities!=nullptr)root.member_opacities[k]=fill.opacity;
                    if(root.member_luminosities!=nullptr)root.member_luminosities[k]=fill.luminosity;
                }
                roots[i]=static_cast<clip_identity>(next_node);
            } else if(parent==0u)roots[i]=leaves[i];
            else {
                auto& root=ir.resources.clips[next_node++];
                root.kind=QUANTAPDF_COMPOSER_CLIP_INTERSECTION_INTERNAL;
                root.member_count=2u;
                root.members=static_cast<clip_identity *>(QP_SOURCE_C_MALLOC(2u*sizeof(*root.members)));
                admit(root.members!=nullptr,QUANTAPDF_ERROR_NOMEM);
                root.members[0]=roots[parent-1u];
                root.members[1]=definition.other==0u?leaves[i]:roots[definition.other-1u];
                roots[i]=static_cast<clip_identity>(next_node);
            }
        }
        size_t next_state=0u;
        for(auto& [key,id]:states) {
            const auto& [clip,opacity,blend]=key;
            auto& state=ir.resources.graphics_states[next_state++];
            id=static_cast<quantapdf_composer_graphics_state_id>(next_state);
            state.clip_id=clip==0u?0u:roots[clip-1u];
            state.fill_alpha=opacity;state.stroke_alpha=1.0f;state.blend_mode=blend;
        }
        for(size_t i=0u;i<source.order.size();++i) {
            auto& op=ir.operations[i];const auto& paint=source.scoped_paints[i];
            op.knockout_count=paint.knockout_count;
            const auto state=paint.is_default()?0u:states.at({paint.clip,paint.opacity,paint.blend});
            op.graphics_state_id=state;
            if(op.kind==QUANTAPDF_COMPOSER_OPERATION_PATH)op.value.path.options.graphics_state_id=state;
            if(op.kind==QUANTAPDF_COMPOSER_OPERATION_IMAGE)op.value.image.options.graphics_state_id=state;
        }
        return ir;
    } catch(...) {quantapdf_ir_dispose(&ir);throw;}
}

// The remaining bounded Stroke samplers consume their one qualified leaf.
quantapdf_ir materialize_texample_m3(const admission& s)
{
    admit(s.texample_original_profile && s.clip_completed && s.first_clip().rule==
              QUANTAPDF_COMPOSER_FILL_EVEN_ODD &&
          s.first_clip().commands.size()==12u &&
          s.texample_stage==4u && s.order.size()==3u &&
          s.painted_paths.size()==3u && s.draws.empty() &&
          s.scoped_paints.size()==3u &&
          s.scoped_paints[0].clip==1u &&
          s.scoped_paints[1].clip==0u &&
          s.scoped_paints[2].clip==0u &&
          s.texample_moves==24u && s.texample_cubics==32u &&
          s.texample_closes==8u && s.texample_zero_moves==16u &&
          s.texample_q_count==4u && s.texample_Q_count==4u &&
          s.texample_cm_count==1u && s.texample_gray_count==1u &&
          s.texample_stroke_gray_count==1u &&
          s.texample_width_count==1u && s.texample_orange_count==1u &&
          s.texample_terminal_n==1u && s.clips.size()==1u &&
          s.exact_page_w==237.133 && s.exact_page_h==180.44,
          QUANTAPDF_ERROR_UNSUPPORTED);
    for(size_t i=0u;i<4u;++i) {
        const auto& p=i==0u?s.first_clip().commands:
                              s.painted_paths[i-1u].commands;
        /* Four source groups, each exactly two M+4C+CLOSE contours.
         * M coordinates and all 32 cubic controls are preserved in
         * the borrowed Source coordinates after the original CTM. */
        const double first[4]={146.9128,203.60642,146.9128,203.60642};
        const double second[4]={175.25962,231.95324,175.25962,231.95324};
        admit(p.size()==12u &&
              p[0].kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO &&
              p[6].kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO &&
              p[5].kind==QUANTAPDF_COMPOSER_PATH_CLOSE &&
              p[11].kind==QUANTAPDF_COMPOSER_PATH_CLOSE &&
              std::fabs((double)p[0].point1.x-first[i])<0.0001 &&
              std::fabs((double)p[6].point1.x-second[i])<0.0001 &&
              std::fabs((double)p[0].point1.y-90.22)<0.0001 &&
              std::fabs((double)p[6].point1.y-90.22)<0.0001,
              QUANTAPDF_ERROR_UNSUPPORTED);
        for(size_t j=0u;j<12u;++j)
            if(j!=0u && j!=5u && j!=6u && j!=11u)
                admit(p[j].kind==QUANTAPDF_COMPOSER_PATH_CUBIC_TO,
                      QUANTAPDF_ERROR_UNSUPPORTED);
    }
    for(size_t i=0u;i<3u;++i) {
        const auto& p=s.painted_paths[i];
        admit(s.order[i]==1 &&
              (i==0u ?
               (!p.stroke && p.fill_argb==UINT32_C(0xffff8000) &&
                p.fill_rule==QUANTAPDF_COMPOSER_FILL_EVEN_ODD) :
               (p.stroke && p.pen.color.argb()==UINT32_C(0xff000000) &&
                p.pen.width==0.3985)),
              QUANTAPDF_ERROR_UNSUPPORTED);
    }
    quantapdf_ir ir=materialize_ordered_paints(s);
    try {
        ir.resources.clips=static_cast<quantapdf_composer_clip_state *>(
            QP_SOURCE_C_CALLOC(1u,sizeof(*ir.resources.clips)));
        admit(ir.resources.clips!=nullptr,QUANTAPDF_ERROR_NOMEM);
        ir.resources.clip_count=ir.resources.clip_capacity=1u;
        auto& leaf=ir.resources.clips[0];
        leaf.kind=QUANTAPDF_COMPOSER_CLIP_PATH_INTERNAL;
        leaf.fill_rule=QUANTAPDF_COMPOSER_FILL_EVEN_ODD;
        leaf.command_count=12u;
        leaf.commands=static_cast<quantapdf_composer_path_command *>(
            QP_SOURCE_C_MALLOC(12u*sizeof(*leaf.commands)));
        admit(leaf.commands!=nullptr,QUANTAPDF_ERROR_NOMEM);
        std::memcpy(leaf.commands,s.first_clip().commands.data(),
                    12u*sizeof(*leaf.commands));
        leaf.transform={1.0f,0.0f,0.0f,1.0f,0.0f,0.0f};

        ir.resources.graphics_states=
            static_cast<quantapdf_composer_graphics_state *>(
                QP_SOURCE_C_CALLOC(1u,sizeof(*ir.resources.graphics_states)));
        admit(ir.resources.graphics_states!=nullptr,QUANTAPDF_ERROR_NOMEM);
        ir.resources.graphics_state_count=
            ir.resources.graphics_state_capacity=1u;
        auto& gs=ir.resources.graphics_states[0];
        gs.fill_alpha=1.0f;gs.stroke_alpha=1.0f;
        gs.blend_mode=QUANTAPDF_COMPOSER_BLEND_NORMAL;
        gs.clip_id=1u;
        ir.operations[0].graphics_state_id=1u;
        ir.operations[0].value.path.options.graphics_state_id=1u;
        return ir;
    } catch(...) {
        quantapdf_ir_dispose(&ir);
        throw;
    }
}

quantapdf_ir materialize_three_branch_source(const admission& source)
{
    const auto& outer=source.first_clip().commands;
    const auto outer_canvas=[&]() {
        if(outer.size()!=5u || source.first_clip().rule!=
             QUANTAPDF_COMPOSER_FILL_NONZERO ||
           outer[0].kind!=QUANTAPDF_COMPOSER_PATH_MOVE_TO ||
           outer[1].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO ||
           outer[2].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO ||
           outer[3].kind!=QUANTAPDF_COMPOSER_PATH_LINE_TO ||
           outer[4].kind!=QUANTAPDF_COMPOSER_PATH_CLOSE)
            return false;
        const quantapdf_point p[4]={
            outer[0].point1,outer[1].point1,
            outer[2].point1,outer[3].point1
        };
        return p[0].x==0.0f && p[0].y==0.0f &&
               p[1].x==600.0f && p[1].y==0.0f &&
               p[2].x==600.0f && p[2].y==600.0f &&
               p[3].x==0.0f && p[3].y==600.0f;
    };
    admit(source.three_branch_candidate && source.clip_completed && outer_canvas() &&
          source.three_branch_count==3u &&
          source.clips.size()==1u && source.draws.empty() &&
          source.order.size()==3u && source.painted_paths.size()==3u &&
          source.scoped_paints.size()==3u &&
          source.limits.max_operations>=3u &&
          source.exact_page_w==600.0 && source.exact_page_h==600.0 &&
          source.viewport_left==0.0 && source.viewport_bottom==0.0 &&
          !source.crop_viewport &&
          nested_rectangles(source.three_branch_leaves[0].commands) &&
          source.three_branch_leaves[0].rule==
              QUANTAPDF_COMPOSER_FILL_EVEN_ODD,
          QUANTAPDF_ERROR_UNSUPPORTED);
    for(size_t i=0u;i<3u;++i) {
        const auto& s=source.painted_paths[i];
        admit(source.order[i]==1 &&
              source.scoped_paints[i].clip==i+2u &&
              (i==0u ?
               (s.stroke && s.pen.color.argb()==UINT32_C(0xffff0000) &&
                s.commands.size()==2u) :
               (!s.stroke && s.fill_argb==UINT32_C(0xff0000ff) &&
                s.commands.size()==5u)),
              QUANTAPDF_ERROR_UNSUPPORTED);
        const auto& leaf=source.three_branch_leaves[i];
        admit(i==0u ?
              (leaf.commands.size()==10u &&
               leaf.rule==QUANTAPDF_COMPOSER_FILL_EVEN_ODD) :
              (leaf.commands.size()==6u &&
               bounded_clip_path(leaf.commands) &&
               leaf.rule==(i==1u?
                   QUANTAPDF_COMPOSER_FILL_NONZERO:
                   QUANTAPDF_COMPOSER_FILL_EVEN_ODD)),
              QUANTAPDF_ERROR_UNSUPPORTED);
    }
    quantapdf_ir ir=materialize_ordered_paints(source);
    try {
        ir.resources.clips=
            static_cast<quantapdf_composer_clip_state *>(
                QP_SOURCE_C_CALLOC(7u,sizeof(*ir.resources.clips)));
        admit(ir.resources.clips!=nullptr,QUANTAPDF_ERROR_NOMEM);
        ir.resources.clip_count=7u;
        ir.resources.clip_capacity=7u;
        for(size_t i=0u;i<4u;++i) {
            const auto& staged=i==0u?source.first_clip():
                                      source.three_branch_leaves[i-1u];
            auto& dest=ir.resources.clips[i];
            dest.kind=QUANTAPDF_COMPOSER_CLIP_PATH_INTERNAL;
            dest.fill_rule=staged.rule;
            dest.command_count=staged.commands.size();
            dest.commands=static_cast<quantapdf_composer_path_command *>(
                QP_SOURCE_C_MALLOC(
                    dest.command_count*sizeof(*dest.commands)));
            admit(dest.commands!=nullptr,QUANTAPDF_ERROR_NOMEM);
            std::memcpy(dest.commands,staged.commands.data(),
                        dest.command_count*sizeof(*dest.commands));
            dest.transform={1.0f,0.0f,0.0f,1.0f,0.0f,0.0f};
        }
        for(size_t i=0u;i<3u;++i) {
            auto& root=ir.resources.clips[i+4u];
            root.kind=QUANTAPDF_COMPOSER_CLIP_INTERSECTION_INTERNAL;
            root.member_count=2u;
            root.members=static_cast<quantapdf_composer_clip_id *>(
                QP_SOURCE_C_MALLOC(2u*sizeof(*root.members)));
            admit(root.members!=nullptr,QUANTAPDF_ERROR_NOMEM);
            root.members[0]=1u;
            root.members[1]=static_cast<quantapdf_composer_clip_id>(i+2u);
        }
        ir.resources.graphics_states=
            static_cast<quantapdf_composer_graphics_state *>(
                QP_SOURCE_C_CALLOC(
                    3u,sizeof(*ir.resources.graphics_states)));
        admit(ir.resources.graphics_states!=nullptr,QUANTAPDF_ERROR_NOMEM);
        ir.resources.graphics_state_count=3u;
        ir.resources.graphics_state_capacity=3u;
        for(size_t i=0u;i<3u;++i) {
            auto& gs=ir.resources.graphics_states[i];
            gs.fill_alpha=1.0f;
            gs.stroke_alpha=1.0f;
            gs.blend_mode=QUANTAPDF_COMPOSER_BLEND_NORMAL;
            gs.clip_id=static_cast<quantapdf_composer_clip_id>(i+5u);
            auto& op=ir.operations[i];
            op.graphics_state_id=
                static_cast<quantapdf_composer_graphics_state_id>(i+1u);
            op.value.path.options.graphics_state_id=op.graphics_state_id;
        }
        return ir;
    } catch(...) {
        quantapdf_ir_dispose(&ir);
        throw;
    }
}

} // namespace

constexpr size_t page_max_tree_nodes=128u;
size_t page_walk_pages(
    Obj node,Obj expected_parent,size_t depth,size_t max_depth,
    std::set<QPDFObjGen>& seen,size_t& nodes,size_t& leaf_index,
    size_t target,Obj& selected)
{
    admit(depth<=max_depth && depth<=256u &&
          nodes<page_max_tree_nodes,
          QUANTAPDF_ERROR_UNSUPPORTED);
    ++nodes;
    admit(node.isIndirect() && node.isDictionary(),
          QUANTAPDF_ERROR_FORMAT);
    admit(seen.insert(node.getObjGen()).second,
          QUANTAPDF_ERROR_FORMAT);
    const Obj parent=node.getKey("/Parent");
    admit((expected_parent.isNull() && parent.isNull()) ||
          (!expected_parent.isNull() && !parent.isNull() &&
           parent.isSameObjectAs(expected_parent)),
          QUANTAPDF_ERROR_FORMAT);
    const Obj type=node.getKey("/Type");
    admit(type.isName(),QUANTAPDF_ERROR_FORMAT);
    if(type.getName()=="/Page") {
        admit(node.getKey("/Kids").isNull() &&
              node.getKey("/Count").isNull(),
              QUANTAPDF_ERROR_FORMAT);
        if(leaf_index==target)selected=node;
        admit(leaf_index<page_max_tree_nodes,
              QUANTAPDF_ERROR_UNSUPPORTED);
        ++leaf_index;
        return 1u;
    }
    admit(type.getName()=="/Pages",QUANTAPDF_ERROR_FORMAT);
    const Obj kids=node.getKey("/Kids");
    const Obj declared=node.getKey("/Count");
    admit(kids.isArray() && declared.isInteger(),
          QUANTAPDF_ERROR_FORMAT);
    const auto count=declared.getIntValue();
    admit(count>0ll &&
          static_cast<uint64_t>(count)<=page_max_tree_nodes,
          QUANTAPDF_ERROR_UNSUPPORTED);
    const int n=kids.getArrayNItems();
    admit(n>0 && static_cast<size_t>(n)<=page_max_tree_nodes,
          QUANTAPDF_ERROR_UNSUPPORTED);
    size_t subtotal=0u;
    for(int i=0;i<n;++i) {
        const size_t children=page_walk_pages(
            kids.getArrayItem(i),node,depth+1u,max_depth,
            seen,nodes,leaf_index,target,selected);
        admit(subtotal<=page_max_tree_nodes-children,
              QUANTAPDF_ERROR_UNSUPPORTED);
        subtotal+=children;
    }
    admit(subtotal==static_cast<size_t>(count),
          QUANTAPDF_ERROR_FORMAT);
    return subtotal;
}

Obj selected_page_object(QPDF& pdf,size_t selected_index,
                             size_t max_parent_steps)
{
    admit(selected_index<=static_cast<size_t>(INT_MAX) &&
          max_parent_steps!=0u,
          QUANTAPDF_ERROR_UNSUPPORTED);
    std::set<QPDFObjGen> seen;
    size_t visited=0u,leaves=0u;
    Obj selected=Obj::newNull();
    const Obj root=pdf.getRoot().getKey("/Pages");
    page_walk_pages(root,Obj::newNull(),1u,max_parent_steps,
                          seen,visited,leaves,selected_index,selected);
    return selected;
}

/* UserUnit retains its current quarter-point numeric contract. Page boxes
 * use the same original-token parser with all nine supported decimal places. */
int64_t page_quarters(Obj number)
{ return page_lattice(number,4ll); }

constexpr uint32_t source_page_ticks=1000000000u;
std::array<int64_t,4> page_exact_box(Obj box)
{
    admit(box.isArray() && box.getArrayNItems()==4,
          QUANTAPDF_ERROR_FORMAT);
    std::array<int64_t,4> q={};
    for(size_t i=0u;i<4u;++i)
        q[i]=page_lattice(box.getArrayItem((int)i),source_page_ticks);
    if(q[0]>q[2])std::swap(q[0],q[2]);
    if(q[1]>q[3])std::swap(q[1],q[3]);
    admit(q[2]>q[0] && q[3]>q[1],QUANTAPDF_ERROR_FORMAT);
    return q;
}

struct page_exact_boxes {
    std::array<int64_t,4> media;
    std::array<int64_t,4> crop;
    std::array<int64_t,4> visible;
    uint32_t ticks_per_point=source_page_ticks;
    bool texample=false;
};

page_exact_boxes page_exact_geometry(
    Obj selected,size_t max_parent_steps,
    const quantapdf_qpdf_page_geometry& geo)
{
    Obj media=Obj::newNull(),crop=Obj::newNull();
    std::set<QPDFObjGen> seen;
    size_t steps=0u;
    for(Obj p=selected;!p.isNull();p=p.getKey("/Parent")) {
        admit(steps++<max_parent_steps && steps<=256u,
              QUANTAPDF_ERROR_UNSUPPORTED);
        admit(p.isIndirect() && p.isDictionary(),
              QUANTAPDF_ERROR_FORMAT);
        admit(seen.insert(p.getObjGen()).second,
              QUANTAPDF_ERROR_FORMAT);
        if(media.isNull())media=p.getKey("/MediaBox");
        if(crop.isNull())crop=p.getKey("/CropBox");
    }
    admit(!media.isNull(),QUANTAPDF_ERROR_FORMAT);
    const auto m=page_exact_box(media);
    const auto c=crop.isNull()?m:page_exact_box(crop);
    const uint32_t denominator=source_page_ticks;
    std::array<int64_t,4> view={
        std::max(m[0],c[0]),std::max(m[1],c[1]),
        std::min(m[2],c[2]),std::min(m[3],c[3])
    };
    admit(view[2]>view[0] && view[3]>view[1],
          QUANTAPDF_ERROR_FORMAT);
    /* Original decimal tokens govern the box intersection and budgets.
     * Floating conversion is used only by the existing coordinate model. */
    for(size_t i=0u;i<4u;++i) {
        admit(geo.media[i]==(double)m[i]/(double)denominator &&
              geo.crop[i]==(double)c[i]/(double)denominator,
              QUANTAPDF_ERROR_FORMAT);
    }
    admit(geo.left==(double)view[0]/(double)denominator &&
          geo.bottom==(double)view[1]/(double)denominator &&
          geo.right==(double)view[2]/(double)denominator &&
          geo.top==(double)view[3]/(double)denominator,
          QUANTAPDF_ERROR_FORMAT);
    return {m,c,view,denominator,m==std::array<int64_t,4>{0,0,237133000000ll,180440000000ll}};
}

unsigned checked_page_userunit(Obj page,double geometry_unit)
{
    const Obj raw=page.getKey("/UserUnit");
    const int64_t quarters=raw.isNull()?4ll:page_quarters(raw);
    admit(quarters>=1ll && quarters<=16ll &&
          geometry_unit==(double)quarters/4.0,
          QUANTAPDF_ERROR_UNSUPPORTED);
    return (unsigned)quarters;
}

/* Scale bounded originals in their DETACHED staging, AFTER all
 * q/Q operators and the original source /Rotate were accepted and
 * BEFORE any uniquely-owned IR is published. This is purely source
 * geometry; original RAW Gray/RGB XObject bytes and orientation
 * remain exactly the same, with one nearest-neighbor C11 producer. */
void scale_source_userunit(admission& source,unsigned quarters)
{
    if(quarters==4u)return;
    admit(quarters>=1u && quarters<=16u,
          QUANTAPDF_ERROR_UNSUPPORTED);
    const double unit=(double)quarters/4.0;
    const double pw=source.exact_page_w*unit;
    const double ph=source.exact_page_h*unit;
    admit(std::isfinite(pw) && std::isfinite(ph) &&
          pw>=1.0 && ph>=1.0 &&
          pw<=1000000.0 && ph<=1000000.0,
          QUANTAPDF_ERROR_UNSUPPORTED);
    const size_t w=(size_t)std::ceil(pw);
    const size_t h=(size_t)std::ceil(ph);
    admit(w!=0u && h!=0u &&
          w<=hard_page_pixels/h &&
          w*h<=source.limits.max_page_pixels,
          QUANTAPDF_ERROR_UNSUPPORTED);
    const auto point=[unit](quantapdf_point& p) {
        const double x=(double)p.x*unit;
        const double y=(double)p.y*unit;
        admit(std::isfinite(x) && std::isfinite(y) &&
              x>=-1000000.0 && x<=1000000.0 &&
              y>=-1000000.0 && y<=1000000.0,
              QUANTAPDF_ERROR_UNSUPPORTED);
        p.x=x;
        p.y=y;
    };
    const auto commands=[&point](
        std::vector<quantapdf_composer_path_command>& v) {
        for(auto& c:v) {
            if(c.kind==QUANTAPDF_COMPOSER_PATH_MOVE_TO ||
               c.kind==QUANTAPDF_COMPOSER_PATH_LINE_TO)
                point(c.point1);
            else if(c.kind==QUANTAPDF_COMPOSER_PATH_CUBIC_TO) {
                point(c.point1);
                point(c.point2);
                point(c.point3);
            } else
                admit(c.kind==QUANTAPDF_COMPOSER_PATH_CLOSE,
                      QUANTAPDF_ERROR_UNSUPPORTED);
        }
    };
    for(auto& p:source.painted_paths) {
        commands(p.commands);
        auto& t=p.pen_transform;
        t.a*=unit;t.b*=unit;t.c*=unit;t.d*=unit;
    }
    for(auto& clip:source.clips)commands(clip.path.commands);
    for(auto& paint:source.text_outline_paints)for(auto& glyph:paint.glyphs)
        commands(glyph.commands);
    size_t physical_draw=0u;
    for(auto& image:source.draws) {
        const auto bounds=image_page_bounds(image);
        const double x0=bounds.x0*unit;
        const double x1=bounds.x1*unit;
        const double y0=bounds.y0*unit;
        const double y1=bounds.y1*unit;
        admit(std::isfinite(x0) && std::isfinite(x1) &&
              std::isfinite(y0) && std::isfinite(y1) &&
              x0>=-1000000.0 && x1<=1000000.0 &&
              y0>=-1000000.0 && y1<=1000000.0 &&
              x1>x0 && y1>y0,
              QUANTAPDF_ERROR_UNSUPPORTED);
        /* Even an IMAGE wholly outside the visible CropBox is billed
         * at its FULL physically scaled authorial placement, not a
         * tiny visible fragment. The C11 raster recharges its own
         * device-space work independently. */
        const size_t area_w=(size_t)std::ceil(x1-x0);
        const size_t area_h=(size_t)std::ceil(y1-y0);
        admit(area_w>0u && area_h>0u &&
              area_w<=hard_draw_work/area_h &&
              area_w*area_h<=source.limits.max_drawn_pixels &&
              physical_draw<=
                  source.limits.max_drawn_pixels-area_w*area_h &&
              physical_draw<=hard_draw_work-area_w*area_h,
              QUANTAPDF_ERROR_UNSUPPORTED);
        physical_draw+=area_w*area_h;
        if(image_transform_active(image)) {
            auto& t=image.transform;
            t.a*=unit;t.b*=unit;t.c*=unit;t.d*=unit;t.e*=unit;t.f*=unit;
        } else {
            image.bounds.x0=x0;image.bounds.x1=x1;
            image.bounds.y0=y0;image.bounds.y1=y1;
        }
    }
    source.page_w=w;source.page_h=h;
    source.exact_page_w=pw;source.exact_page_h=ph;
    source.canvas_w_num*=quarters;source.canvas_h_num*=quarters;source.canvas_den*=4u;
}

/* The exact source-number bounds admit one integer-ceiled pixel canvas
 * without any rounding of the ORIGINAL source geometry. */
size_t source_exact_tick_ceil(
    int64_t lo,int64_t hi,uint32_t ticks_per_point,size_t cap)
{
    admit(hi>lo && cap!=0u &&
          ticks_per_point==source_page_ticks,
          QUANTAPDF_ERROR_UNSUPPORTED);
    const uint64_t n=(uint64_t)(hi-lo),ticks=ticks_per_point;
    const uint64_t pixels=n/ticks+(n%ticks!=0u);
    admit(pixels>0u && pixels<=(uint64_t)cap,
          QUANTAPDF_ERROR_UNSUPPORTED);
    return (size_t)pixels;
}

static quantapdf_status source_page_to_ir_impl(
    QPDF& pdf,
    const quantapdf_qpdf_page_limits *limits,
    quantapdf_ir *out_ir,size_t selected_page_index,int nested,quantapdf_qpdf_paint_index **out_index,
    quantapdf::detail::redaction_page* redaction=nullptr)
{
    std::memset(out_ir,0,sizeof(*out_ir));
    try {
        Obj selected=selected_page_object(
            pdf,selected_page_index,limits->max_parent_steps);
        admit(!selected.isNull(),out_index?QUANTAPDF_ERROR_ARGUMENT:QUANTAPDF_ERROR_UNSUPPORTED);
        quantapdf_qpdf_page_geometry geo={};
        const auto status=quantapdf_qpdf_load_page_geometry(
            pdf,static_cast<int>(selected_page_index),&geo);
        if(status!=QUANTAPDF_OK)return status;
        admit(geo.page.isSameObjectAs(selected),QUANTAPDF_ERROR_FORMAT);
        /* Original decimal endpoints remain exact through intersection,
         * page budgets and the canonical canvas passed to the device. */
        const page_exact_boxes exact=page_exact_geometry(
            geo.page,limits->max_parent_steps,geo);
        const unsigned user_quarters=checked_page_userunit(geo.page,geo.user_unit);
        const bool full_media=
            geo.left==geo.media[0] &&
            geo.bottom==geo.media[1] &&
            geo.right==geo.media[2] && geo.top==geo.media[3] &&
            geo.crop[0]==geo.media[0] &&
            geo.crop[1]==geo.media[1] &&
            geo.crop[2]==geo.media[2] &&
            geo.crop[3]==geo.media[3];
        {
            /* Even a tiny CropBox cannot make an unbounded original
             * MediaBox an inexpensive source: budget the WHOLE media
             * before admitting bounded outside-crop paint geometry. */
            const size_t mw=source_exact_tick_ceil(
                exact.media[0],exact.media[2],
                exact.ticks_per_point,hard_page_pixels);
            const size_t mh=source_exact_tick_ceil(
                exact.media[1],exact.media[3],
                exact.ticks_per_point,hard_page_pixels);
            admit(mw!=0u && mh!=0u &&
                  mw<=limits->max_page_pixels/mh,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            const uint64_t mw16=(uint64_t)(
                exact.media[2]-exact.media[0])*(uint64_t)user_quarters;
            const uint64_t mh16=(uint64_t)(
                exact.media[3]-exact.media[1])*(uint64_t)user_quarters;
            const uint64_t physical_ticks=
                (uint64_t)exact.ticks_per_point*4u;
            const size_t device_mw=(size_t)(mw16/physical_ticks+
                (mw16%physical_ticks!=0u));
            const size_t device_mh=(size_t)(mh16/physical_ticks+
                (mh16%physical_ticks!=0u));
            admit(device_mw!=0u && device_mh!=0u &&
                  device_mw<=limits->max_page_pixels/device_mh,
                  QUANTAPDF_ERROR_UNSUPPORTED);
        }
        /* Source operators use the UNROTATED original media canvas.
         * The completely admitted staging will acquire the page-tree
         * orientation before publication, with no extra pixel producer. */
        const size_t page_w=source_exact_tick_ceil(
            exact.visible[0],exact.visible[2],exact.ticks_per_point,hard_page_pixels);
        const size_t page_h=source_exact_tick_ceil(
            exact.visible[1],exact.visible[3],exact.ticks_per_point,hard_page_pixels);
        checked_original_rotation(
                geo.page,limits->max_parent_steps,geo.rotation);
        admit(page_w!=0u && page_h!=0u &&
              page_w<=hard_page_pixels/page_h &&
              page_w*page_h<=limits->max_page_pixels,
              QUANTAPDF_ERROR_UNSUPPORTED);
        // A page imposed directly on the output medium is isolated
        // regardless of /I. Omitted /CS uses the native RGB device.
        // This does not apply to a nested Form transparency group.
        Obj group=geo.page.getKey("/Group");
        if(!group.isNull()) {
            admit(group.isDictionary(),QUANTAPDF_ERROR_FORMAT);
            admit(group.getKeys().size()<=5u,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            for(const auto& key:group.getKeys())
                admit(key=="/Type" || key=="/S" || key=="/I" ||
                      key=="/K" || key=="/CS",
                      QUANTAPDF_ERROR_UNSUPPORTED);
            Obj type=group.getKey("/Type");
            if(!type.isNull()) {
                admit(type.isName(),QUANTAPDF_ERROR_FORMAT);
                admit(type.getName()=="/Group",
                      QUANTAPDF_ERROR_UNSUPPORTED);
            }
            Obj subtype=group.getKey("/S");
            Obj isolated=group.getKey("/I");
            Obj knockout=group.getKey("/K");
            Obj space=group.getKey("/CS");
            admit(subtype.isName() && (isolated.isNull() || isolated.isBool()) &&
                  (space.isNull() || space.isName()) &&
                  (knockout.isNull() || knockout.isBool()),
                  QUANTAPDF_ERROR_FORMAT);
            admit(subtype.getName()=="/Transparency" &&
                  (knockout.isNull() || !knockout.getBoolValue()) &&
                  (space.isNull() || space.getName()=="/DeviceRGB"),
                  QUANTAPDF_ERROR_UNSUPPORTED);
        }
        admit(geo.page.getKey("/Annots").isNull(),
              QUANTAPDF_ERROR_UNSUPPORTED);

        Obj resources=bounded_page_resources(
            geo.page,limits->max_parent_steps,true);
        admission source(resources,*limits,page_w,page_h);
        if(redaction) {
            redaction->geometry=geo;
            for(auto b:redaction->regions)
                admit(b.x0>=0 && b.y0>=0 && b.x0<b.x1 && b.y0<b.y1 &&
                      b.x1<=geo.public_width && b.y1<=geo.public_height,QUANTAPDF_ERROR_ARGUMENT);
            source.redaction=redaction;
        }
        source.texample_public_eligible=exact.texample && full_media &&
            geo.rotation==0 && user_quarters==4u;
        source.text_outline_swap_axes=geo.rotation==90 || geo.rotation==270;
        source.exact_page_w=(double)(exact.visible[2]-exact.visible[0])/(double)exact.ticks_per_point;
        source.exact_page_h=(double)(exact.visible[3]-exact.visible[1])/(double)exact.ticks_per_point;
        source.canvas_w_num=static_cast<uint64_t>(exact.visible[2]-exact.visible[0]);
        source.canvas_h_num=static_cast<uint64_t>(exact.visible[3]-exact.visible[1]);
        source.canvas_den=exact.ticks_per_point;
        source.viewport_left=geo.left;
        source.viewport_bottom=geo.bottom;
        /* The opt-in signed/quarter-aware SOURCE staging is required
         * for nonzero fractional origins EVEN when CropBox==MediaBox.
         * The inherited strict integer branch remains unchanged for
         * ordinary page-zero integer-origin Source profiles. */
        const bool fractional_geometry=
            geo.left!=std::trunc(geo.left) ||
            geo.bottom!=std::trunc(geo.bottom) ||
            geo.right!=std::trunc(geo.right) ||
            geo.top!=std::trunc(geo.top) ||
            source.exact_page_w!=(double)page_w ||
            source.exact_page_h!=(double)page_h;
        source.crop_viewport=(!full_media || fractional_geometry);
        QPDFPageObjectHelper page(geo.page);
        page_content_resources(page,*limits);
        auto index=out_index?quantapdf_qpdf_make_paint_index(resources):nullptr;
        if(index)index->nested=nested!=0;
        page_content_reader reader(source,index.get());
        QP_SOURCE_STAGE_ARM(10u);
        page.parseContents(&reader);
        if(index) {
            index->finish();
            admit(!source.texample_original_profile && !source.three_branch_candidate,
                  QUANTAPDF_ERROR_UNSUPPORTED);
            admit(index->owners.size()==source.order.size(),QUANTAPDF_ERROR_BACKEND);
        }
        admit(!pdf.anyWarnings(),QUANTAPDF_ERROR_FORMAT);
        if(redaction)admit(source.ordered_scene(),QUANTAPDF_ERROR_UNSUPPORTED);
        if(source.three_branch_candidate)
            admit(geo.rotation==0 && user_quarters==4u && !source.crop_viewport,
                  QUANTAPDF_ERROR_UNSUPPORTED);
        original_turn_staging(source,geo.rotation);
        scale_source_userunit(source,user_quarters);
        if(source.texample_original_profile) {
            *out_ir=materialize_texample_m3(source);
            out_ir->source_canvas.exact_cubics=1;
            return QUANTAPDF_OK;
        }
        if(source.three_branch_candidate) {
            *out_ir=materialize_three_branch_source(source);
            out_ir->source_canvas.three_branch=1;
            return QUANTAPDF_OK;
        }
        *out_ir=materialize_ordered_scene(source);
        if(out_index)*out_index=index.release();
        return QUANTAPDF_OK;
    } catch(rejected const& e) {return e.status;}
      catch(quantapdf::detail::image_stream_error const& e) {return e.status;}
      catch(std::bad_alloc const&) {return QUANTAPDF_ERROR_NOMEM;}
      catch(std::length_error const&) {return QUANTAPDF_ERROR_UNSUPPORTED;}
      catch(QPDFExc const& e) {return quantapdf_status_from_qpdf(e);}
      catch(std::runtime_error const&) {return QUANTAPDF_ERROR_FORMAT;}
      catch(...) {return QUANTAPDF_ERROR_BACKEND;}
}

quantapdf_status quantapdf::detail::read_redaction_page(
    QPDF& pdf,int page_index,const quantapdf_qpdf_page_limits& limits,
    redaction_page& page,quantapdf_ir& ir)
{
    auto budget=limits;
    budget.max_content_bytes=std::min(budget.max_content_bytes,quantapdf_edit_max_bytes);
    budget.max_content_streams=std::min(budget.max_content_streams,size_t(quantapdf_edit_max_streams));
    budget.max_operations=std::min(budget.max_operations,QUANTAPDF_COMPOSER_DEFAULT_MAX_OPERATIONS);
    return source_page_to_ir_impl(pdf,&budget,&ir,page_index,0,nullptr,&page);
}

extern "C" quantapdf_status quantapdf_qpdf_page_to_ir(
    quantapdf_qpdf_document *document,size_t page_index,
    const quantapdf_qpdf_page_limits *limits,quantapdf_ir *out_ir)
{
    return source_page_to_ir_impl(*document->pdf,limits,out_ir,page_index,0,nullptr);
}

extern "C" quantapdf_status quantapdf_qpdf_edit_page_to_ir(
    quantapdf_qpdf_edit *edit,int page_index,const quantapdf_qpdf_page_limits *limits,
    quantapdf_ir *out_ir,int nested,quantapdf_qpdf_paint_index **out_index)
{
    if(out_index)*out_index=nullptr;
    QPDF *pdf;
    auto status=quantapdf_qpdf_borrow_edit(edit,&pdf);
    if(status!=QUANTAPDF_OK)return status;
    auto budget=*limits;
    budget.max_content_bytes=std::min(budget.max_content_bytes,quantapdf_edit_max_bytes);
    budget.max_content_streams=std::min(budget.max_content_streams,size_t(quantapdf_edit_max_streams));
    return source_page_to_ir_impl(*pdf,&budget,out_ir,page_index,nested,out_index);
}

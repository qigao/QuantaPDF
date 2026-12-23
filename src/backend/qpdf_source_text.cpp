#include "qpdf_document_internal.h"
#include "qpdf_edit.h"
#include "qpdf_image_stream.h"
#include "adobe_cjk.h"
#include "base14_metrics.h"
#include "glyph_names.h"
#include "qpdf_text.h"
#include "qpdf_page_ir.h"
#include "qpdf_redact.h"
#include "ttf_font.h"
#ifdef _WIN32
#include "installed_cjk_font.h"
#endif
#include "snapshot/text_snapshot.h"
#include <qpdf/Pipeline.hh>
#include <qpdf/QPDFExc.hh>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <limits>
#include <iterator>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include <type_traits>

#ifdef QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST
extern "C" void quantapdf_source_stage_oom_arm(unsigned) noexcept;
#define QP_TEXT_STACK_GROW(v) do { if((v).size()==(v).capacity())quantapdf_source_stage_oom_arm(11u); } while(0)
#else
#define QP_TEXT_STACK_GROW(v) ((void)0)
#endif

namespace {
using Obj = QPDFObjectHandle;
namespace cjk=quantapdf::detail::adobe_cjk;
using quantapdf::detail::device_space;
constexpr size_t byte_limit = 8u*1024u*1024u;
constexpr size_t max_form_depth = QUANTAPDF_PAGE_OBJECT_PATH_CAPACITY-1u;
// Each retained command is copied once into the detached IR. Count the
// payload even on outline-cache hits, independently of cached design points.
constexpr size_t glyph_payload_limit = 4u*1024u*1024u;
constexpr size_t outline_cache_limit = 8192u;
using failure=quantapdf::detail::image_stream_error;
void need(bool ok, quantapdf_status status = QUANTAPDF_ERROR_FORMAT)
{ if (!ok) throw failure{status}; }
void supported(bool ok) { need(ok, QUANTAPDF_ERROR_UNSUPPORTED); }
double number(Obj v)
{ need(v.isNumber()); double n = v.getNumericValue(); need(std::isfinite(n)); return n; }
class sink final : public Pipeline {
public:
    explicit sink(size_t limit) : Pipeline("native text", nullptr), limit(limit) {}
    void write(unsigned char const *data, size_t count) override
    { supported(count <= limit-bytes.size()); bytes.append(reinterpret_cast<char const *>(data),count); }
    void finish() override { finished = true; }
    std::string bytes;
    size_t limit;
    bool finished = false;
};
std::string decode(Obj stream, size_t limit)
{
    need(stream.isStream()); auto d = stream.getDict();
    supported(d.getKey("/F").isNull() && d.getKey("/FFilter").isNull() && d.getKey("/FDecodeParms").isNull());
    Obj f = d.getKey("/Filter");
    need(f.isNull() || f.isName() || f.isArray());
    auto check = [](Obj v) { need(v.isName()); supported(v.getName() != "/Crypt"); };
    if (f.isName()) check(f);
    if (f.isArray()) { supported(f.getArrayNItems() <= 16); for (int i=0;i<f.getArrayNItems();++i) check(f.getArrayItem(i)); }
    supported(stream.pipeStreamData(nullptr,nullptr,0,qpdf_dl_specialized,true,true));
    sink output(limit); bool filtered = false;
    need(stream.pipeStreamData(&output,&filtered,0,qpdf_dl_specialized,true,true) && filtered && output.finished);
    return std::move(output.bytes);
}
void utf8(std::string& out, unsigned cp)
{
    need(cp > 0 && cp <= 0x10ffffu && !(cp >= 0xd800u && cp <= 0xdfffu));
    if (cp < 0x80u) out += static_cast<char>(cp);
    else if (cp < 0x800u) { out += static_cast<char>(0xc0u|(cp>>6)); out += static_cast<char>(0x80u|(cp&63)); }
    else if (cp < 0x10000u) { out += static_cast<char>(0xe0u|(cp>>12)); out += static_cast<char>(0x80u|((cp>>6)&63)); out += static_cast<char>(0x80u|(cp&63)); }
    else { out += static_cast<char>(0xf0u|(cp>>18)); out += static_cast<char>(0x80u|((cp>>12)&63)); out += static_cast<char>(0x80u|((cp>>6)&63)); out += static_cast<char>(0x80u|(cp&63)); }
}
std::string unicode(std::string const& bytes)
{
    need(!bytes.empty() && bytes.size()%2u == 0); supported(bytes.size() <= 64u);
    std::string result;
    auto unit = [&](size_t i) { return static_cast<unsigned char>(bytes[i])*256u+static_cast<unsigned char>(bytes[i+1u]); };
    for (size_t i=0;i<bytes.size();i+=2u) {
        unsigned cp=unit(i);
        if (cp>=0xd800u && cp<=0xdbffu) { need(i+3u<bytes.size()); unsigned low=unit(i+2u); need(low>=0xdc00u && low<=0xdfffu); cp=0x10000u+((cp-0xd800u)<<10)+(low-0xdc00u); i+=2u; }
        utf8(result,cp);
    }
    return result;
}

/* A CMap is data, never executable PostScript. Only the code spaces and
 * mapping sections appropriate to the stream's role affect decoding. */
struct token { std::string value; bool hex=false; };
class cmap_lexer {
public:
    explicit cmap_lexer(std::string const& bytes) : bytes(bytes) {}
    token next()
    {
        while (at<bytes.size()) {
            unsigned char c=static_cast<unsigned char>(bytes[at]);
            if (c==0 || c==9 || c==10 || c==12 || c==13 || c==32) { ++at; continue; }
            if (c=='%') { while (at<bytes.size() && bytes[at]!='\n' && bytes[at]!='\r') ++at; continue; }
            break;
        }
        if (at==bytes.size()) return {};
        char c=bytes[at++];
        if (c=='<' && at<bytes.size() && bytes[at]!='<') {
            std::string result; int high=-1; bool ended=false;
            while (at<bytes.size()) {
                unsigned char v=static_cast<unsigned char>(bytes[at++]);
                if (v=='>') { ended=true; break; }
                if (v==0 || v==9 || v==10 || v==12 || v==13 || v==32) continue;
                int n=v>='0' && v<='9' ? v-'0' : v>='a' && v<='f' ? v-'a'+10 : v>='A' && v<='F' ? v-'A'+10 : -1;
                need(n>=0); if (high<0) high=n; else { result+=static_cast<char>(high*16+n); high=-1; }
                supported(result.size()<=64u);
            }
            need(ended && high<0 && !result.empty()); return {result,true};
        }
        if (c=='(') {
            size_t depth=1;
            while (at<bytes.size() && depth) {
                char v=bytes[at++];
                if (v=='\\') { need(at<bytes.size()); ++at; }
                else if (v=='(') ++depth; else if (v==')') --depth;
            }
            need(depth==0); return {"(string)",false};
        }
        if ((c=='<' || c=='>') && at<bytes.size() && bytes[at]==c) { ++at; return {std::string(2,c),false}; }
        if (c=='[' || c==']' || c=='{' || c=='}') return {std::string(1,c),false};
        std::string result(1,c);
        while (at<bytes.size()) {
            char v=bytes[at];
            if (v==0 || v==' ' || v=='\t' || v=='\r' || v=='\n' || v=='\f' || v=='%' || v=='<' || v=='>' || v=='[' || v==']' || v=='(' || v=='/' || v=='{' || v=='}') break;
            result+=v; ++at;
        }
        return {result,false};
    }
private:
    std::string const& bytes; size_t at=0;
};
// ISO 32000-1 §9.7.6.2 bounds each byte separately. Two ranges must
// neither intersect nor allow a shorter code to prefix a longer one.
struct code_space {
    std::string low,high;
    bool matches(std::string_view bytes) const
    {
        if(bytes.size()!=low.size())return false;
        for(size_t i=0;i<low.size();++i) {
            const unsigned char b=bytes[i],lo=low[i],hi=high[i];
            if(b<lo || b>hi)return false;
        }
        return true;
    }
    bool overlaps(const code_space& other) const
    {
        for(size_t i=0;i<std::min(low.size(),other.low.size());++i) {
            const unsigned char lo=low[i],hi=high[i],other_lo=other.low[i],other_hi=other.high[i];
            if(hi<other_lo || other_hi<lo)return false;
        }
        return true;
    }
};

unsigned cmap_integer(const token& t,unsigned limit)
{
    need(!t.hex && !t.value.empty());
    unsigned n=0;
    for(char c:t.value) {
        need(c>='0' && c<='9');
        const auto digit=static_cast<unsigned>(c-'0');
        supported(n<=(limit-digit)/10u);
        n=n*10u+digit;
    }
    return n;
}

void increment_code(std::string& bytes)
{
    size_t i=bytes.size();
    while(i && static_cast<unsigned char>(bytes[i-1u])==255u)bytes[--i]=0;
    need(i>0);
    bytes[i-1u]=static_cast<char>(static_cast<unsigned char>(bytes[i-1u])+1u);
}

const cjk::collection *adobe_collection(Obj info)
{
    if(!info.isDictionary())return nullptr;
    auto registry=info.getKey("/Registry"),ordering=info.getKey("/Ordering");
    if(!registry.isString() || registry.getStringValue()!="Adobe" ||
       !ordering.isString())return nullptr;
    const auto name=ordering.getStringValue();
    for(auto owner:cjk::collections)if(owner->ordering==name) {
        auto supplement=info.getKey("/Supplement");
        need(supplement.isInteger() && supplement.getIntValue()>=0);
        return owner;
    }
    return nullptr;
}

std::string collection_text(const cjk::collection& owner,unsigned cid)
{
    const auto scalars=owner.unicode(cid);
    if(scalars.empty())return "\xef\xbf\xbd";
    std::string result;
    for(auto cp:scalars)utf8(result,cp);
    return result;
}

unsigned code_value(std::string_view bytes)
{
    unsigned code=0;
    for(unsigned char c:bytes)code=code*256u+c;
    return code;
}

struct cmap {
    enum class role { encoding, to_unicode };
    // Adobe Technical Note 5014, usecmap. One expansion budget covers
    // the chain, including declarations shadowed by a derived map.
    static constexpr size_t max_levels=5u;
    struct budget {size_t mappings=0u,visits=0u;};
    bool identity=false;
    const cjk::collection *ucs2=nullptr;
    const cjk::encoding *predefined=nullptr;
    std::vector<code_space> spaces;
    // Preserve the original bytes, including leading zeroes. Code 20 and
    // code 0020 can identify different characters in the same string.
    std::map<std::string,std::string,std::less<>> values;
    std::map<std::string,unsigned,std::less<>> cids,notdef;
    size_t entries() const {return values.size()+cids.size()+notdef.size();}
    bool in_space(std::string_view bytes) const
    {
        for(const auto& space:spaces)if(space.matches(bytes))return true;
        return false;
    }
    std::string_view next_code(std::string_view bytes) const
    {
        for(const auto& space:spaces) {
            const auto prefix=bytes.substr(0,space.low.size());
            if(space.matches(prefix))return prefix;
        }
        throw failure{QUANTAPDF_ERROR_FORMAT};
    }
    void add_space(std::string low,std::string high)
    {
        supported(spaces.size()<256u);
        code_space range{std::move(low),std::move(high)};
        need(range.matches(range.low)); // Each lower bound must be <= its upper bound.
        for(const auto& other:spaces)need(!range.overlaps(other));
        spaces.push_back(std::move(range));
    }
    void section(cmap_lexer& lexer,const std::string& op,unsigned count,budget& used)
    {
        const bool range=op.ends_with("range");
        const bool bf=op.starts_with("beginbf");
        const bool missing=op.starts_with("beginnotdef");
        for(unsigned i=0;i<count;++i) {
            auto first=lexer.next();
            need(first.hex);
            supported(first.value.size()<=4u);
            auto last=range?lexer.next():first;
            need(last.hex && first.value.size()==last.value.size() && first.value<=last.value);
            if(op=="begincodespacerange") {
                add_space(std::move(first.value),std::move(last.value));
                continue;
            }
            auto dest=lexer.next();
            const bool array=bf && range && !dest.hex && dest.value=="[";
            unsigned cid=0;
            if(bf)need(array || dest.hex);
            else cid=cmap_integer(dest,65535u);
            // Expand only bounded mappings, including ranges ending at ffffffff.
            auto& key=first.value;
            for(;;) {
                supported(++used.mappings<=65536u);
                if(bf) {
                    auto value=array?unicode_hex(lexer.next()):unicode(dest.value);
                    need(values.emplace(key,std::move(value)).second);
                } else {
#ifdef QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST
                    quantapdf_source_stage_oom_arm(16u);
#endif
                    need((missing?notdef:cids).emplace(key,cid).second);
                }
                if(key==last.value)break;
                increment_code(key);
                if(bf && !array)increment_code(dest.value);
                if(!bf && !missing) {need(cid<65535u);++cid;}
            }
            if(array) {const auto end=lexer.next();need(!end.hex && end.value=="]");}
        }
        const auto end=lexer.next();
        need(!end.hex && end.value=="end"+op.substr(5));
    }
    // Read the most specific definitions first. Each local map enforces
    // uniqueness within one stream, then merge transfers only missing keys.
    // No parent object or decoded stream survives construction.
    cmap(Obj stream,role purpose,size_t& font_bytes,Obj collection=Obj::newNull())
    {
        std::array<Obj,max_levels> chain;
        size_t depth=0;
        budget used;
        std::string expected;
        for(;;) {
            for(size_t i=0;i<depth;++i)need(!chain[i].isSameObjectAs(stream));
            supported(depth<max_levels);
            if(stream.isName() && (depth || purpose==role::encoding)) {
                const auto name=stream.getName();
                if(purpose==role::encoding && name!="/Identity-H") {
                    predefined=cjk::find(name);
                    supported(predefined!=nullptr);
                    need(adobe_collection(collection)==predefined->owner);
                    for(const auto& range:predefined->spaces)
                        add_space(std::string(range.low),std::string(range.high));
                } else {
                    identity=purpose==role::encoding;
                    if(!identity)for(auto owner:cjk::collections)if(name==owner->ucs2)ucs2=owner;
                    supported(identity || ucs2);
                    add_space(std::string(2,'\0'),std::string(2,char(0xff)));
                }
                need(expected.empty() || expected==name);
                break;
            }
            need(stream.isStream());
            chain[depth++]=stream;
            auto dict=stream.getDict();
            if(purpose==role::encoding)check_encoding(dict,collection);
            auto parent=dict.getKey("/UseCMap");
#ifdef QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST
            if(depth>1u)quantapdf_source_stage_oom_arm(21u);
#endif
            cmap local;
            auto& current=depth==1u?*this:local;
            expected=current.read(stream,purpose,!parent.isNull(),expected,used,font_bytes);
            if(depth>1u) {
                values.merge(local.values);
                cids.merge(local.cids);
                notdef.merge(local.notdef);
                if(parent.isNull())spaces=std::move(local.spaces);
            }
            if(parent.isNull())break;
            stream=parent;
        }
        for(const auto& entry:values)need(in_space(entry.first));
        for(const auto& entry:cids)need(in_space(entry.first));
        for(const auto& entry:notdef)need(in_space(entry.first));
    }
private:
    cmap()=default;
    static void check_encoding(Obj dict,Obj collection)
    {
        auto type=dict.getKey("/Type");
        need(type.isNull() || type.isNameAndEquals("/CMap"));
        auto mode=dict.getKey("/WMode");
        need(mode.isNull() || mode.isInteger());
        supported(mode.isNull() || mode.getIntValue()==0);
        auto info=dict.getKey("/CIDSystemInfo");
        if(info.isNull())return;
        need(info.isDictionary() && collection.isDictionary());
        for(const auto* key:{"/Registry","/Ordering"}) {
            auto source=info.getKey(key),target=collection.getKey(key);
            need(source.isString() && target.isString() && source.getStringValue()==target.getStringValue());
        }
    }
    std::string read(Obj stream,role purpose,bool inherits,const std::string& expected,
                     budget& used,size_t& font_bytes)
    {
        const bool encoding=purpose==role::encoding;
        auto declared=stream.getDict().getKey("/CMapName");
        need(declared.isNull() || declared.isName());
        std::string name=declared.isNull()?"":declared.getName(),parent_name;
        const auto bytes=decode(stream,std::min(size_t(1024u*1024u),byte_limit-font_bytes));
        font_bytes+=bytes.size();
        cmap_lexer lexer(bytes); token previous; bool began=false,ended=false,ranges=false;
        for (;;) {
            supported(++used.visits<=200000u); token t=lexer.next(); if (t.value.empty()) break;
            if (!t.hex && t.value=="usecmap") {
                // The PDF dictionary supplies the resource. Never search for
                // a named external file or execute a PostScript operator.
                supported(inherits);
                need(began && !ended && !ranges && parent_name.empty() && !previous.hex &&
                     previous.value.starts_with('/') && previous.value.size()>1u);
                parent_name=std::move(previous.value);
                previous={};
                continue;
            }
            if (!t.hex && t.value=="begincmap") { need(!began && !ended); began=true; }
            if (!t.hex && t.value=="endcmap") { need(began && !ended); ended=true; }
            const bool bf=t.value=="beginbfchar" || t.value=="beginbfrange";
            const bool cid=t.value=="beginnotdefchar" || t.value=="beginnotdefrange" ||
                t.value=="begincidchar" || t.value=="begincidrange";
            if (!t.hex && (t.value=="begincodespacerange" || bf || cid)) {
                need(began && !ended);
                supported(encoding?!bf:!cid);
                need(!inherits || t.value!="begincodespacerange");
                ranges=true;
                section(lexer,t.value,cmap_integer(previous,65536u),used);
                previous={};
                continue;
            }
            if(!t.hex && t.value=="usefont") {
                need(began && !ended);
                supported(encoding && !previous.hex && previous.value=="0");
                previous={};
                continue;
            }
            if (!t.hex && (t.value=="/WMode" || t.value=="/CMapType")) {
                token mode=lexer.next();
                supported(!mode.hex && mode.value==(t.value=="/WMode"?"0":encoding?"1":"2"));
            }
            if(!t.hex && t.value=="/CMapName") {
                auto value=lexer.next();
                need(!value.hex && value.value.starts_with('/') && value.value.size()>1u &&
                     (name.empty() || name==value.value));
                name=std::move(value.value);
            }
            supported(!t.hex && t.value!="/UseCMap");
            bool literal=!t.value.empty() && t.value.front()=='/';
            if (!literal) {
                size_t start=(t.value.front()=='+' || t.value.front()=='-')?1u:0u;
                bool digit=false,dot=false,valid=true;
                for(size_t i=start;i<t.value.size();++i) {
                    char c=t.value[i];
                    if(c>='0' && c<='9') digit=true;
                    else if(c=='.' && !dot) dot=true;
                    else valid=false;
                }
                literal=valid && digit;
            }
            static const char *boilerplate[]={"(string)","<<",">>","findresource","begin","dict","def","end","currentdict","defineresource","pop","CMapName","begincmap","endcmap"};
            for(auto word:boilerplate) if(t.value==word) literal=true;
            supported(literal);
            previous=std::move(t);
        }
        need(began && ended && (inherits || !spaces.empty()));
        need(expected.empty() || name==expected);
        return parent_name;
    }
    static std::string unicode_hex(token const& t) { need(t.hex); return unicode(t.value); }
};
unsigned winansi_metric_code(unsigned c)
{
    // PDF WinAnsi uses /bullet in the positions unassigned by Windows-1252.
    if(c==127u || c==129u || c==141u || c==143u || c==144u || c==157u) return 149u;
    if(c==160u) return 32u;
    if(c==173u) return 45u;
    return c;
}
unsigned winansi(unsigned c)
{
    c=winansi_metric_code(c);
    supported(c>=32u);
    return quantapdf::detail::latin_glyphs[c-32u].scalar;
}

struct glyph_difference {
    std::string name, text;
    unsigned scalar=0u;
    unsigned metric=0u;
};

// Resolve an Adobe-style name once per changed byte. A sequence can be
// extracted as text, but only a single scalar can address a Unicode cmap.
glyph_difference resolve_glyph_name(std::string name)
{
    using quantapdf::detail::latin_glyphs;
    glyph_difference result{std::move(name),{}};
    std::string_view rest=result.name;
    rest=rest.substr(0,rest.find('.'));
    unsigned count=0u;
    const auto append=[&](unsigned cp) {
        if(!cp || cp>0x10ffffu || (cp>=0xd800u && cp<=0xdfffu))return false;
        utf8(result.text,cp);
        result.scalar=++count==1u?cp:0u;
        return true;
    };
    const auto component=[&](std::string_view part) {
        if(part.empty())return false;
        for(const auto& item:latin_glyphs)
            if(part==item.name)return append(item.scalar);
        const bool units=part.starts_with("uni");
        if(!part.starts_with('u'))return false;
        part.remove_prefix(units?3u:1u);
        if(part.size()<4u || (units?part.size()%4u!=0u:part.size()>6u))return false;
        while(!part.empty()) {
            const size_t length=units?4u:part.size();
            unsigned cp=0u;
            for(char c:part.substr(0,length)) {
                if(c>='0' && c<='9')cp=cp*16u+unsigned(c-'0');
                else if(c>='A' && c<='F')cp=cp*16u+10u+unsigned(c-'A');
                else return false;
            }
            if(!append(cp))return false;
            part.remove_prefix(length);
        }
        return true;
    };
    for(;;) {
        const auto split=rest.find('_');
        if(!component(rest.substr(0,split))) {
            // An exact custom post name may still select one outline.
            result.text.clear();result.scalar=0u;
            return result;
        }
        if(split==std::string_view::npos)break;
        rest.remove_prefix(split+1u);
    }
    if(result.scalar) {
        for(unsigned i=32u;i<256u;++i)
            if(latin_glyphs[i-32u].scalar==result.scalar) {result.metric=i;break;}
    }
    return result;
}
struct font {
    using contour=quantapdf::detail::ttf_outline_contour;
    std::optional<cmap> encoding_map,to_unicode;
    const cjk::collection *owner=nullptr;
    std::map<unsigned,double> widths;
    std::map<unsigned,glyph_difference> differences;
    bool post_resolved=false;
    bool ansi=false, standard=true, base14=false, cid=false, symbolic=false;
    double default_width=0, ascent=0, descent=0;
    quantapdf_composer_font base=QUANTAPDF_COMPOSER_FONT_HELVETICA;
    std::string outline_bytes;
    quantapdf::detail::ttf_font_face outline_face;
#ifdef _WIN32
    std::string family;
    bool bold=false;
#endif
    // An explicit CIDToGIDMap or the lazily resolved single-byte glyph map.
    std::vector<uint16_t> glyph_ids;
    std::map<unsigned,std::vector<contour>> outlines_by_gid;
    font(Obj object, bool geometry,bool outlines,size_t& font_bytes)
    {
        need(object.isDictionary()); Obj subtype=object.getKey("/Subtype"); need(subtype.isName());
        std::string type=subtype.getName(); supported(type=="/Type1" || type=="/TrueType" || type=="/Type0");
        cid=type=="/Type0"; Obj metrics=object;
        // Encoding selects CIDs for widths and glyphs. ToUnicode is an
        // independent observation of the original codes, never a glyph map.
        if(!outlines || geometry) {
            Obj unicode_map=object.getKey("/ToUnicode");
            if(!unicode_map.isNull())to_unicode.emplace(unicode_map,cmap::role::to_unicode,font_bytes);
        }
        const bool has_cmap=to_unicode.has_value();
        if (cid) {
            Obj encoding=object.getKey("/Encoding");
            supported(encoding.isStream() || encoding.isName());
            const bool direct_identity=encoding.isNameAndEquals("/Identity-H");
            if(direct_identity && to_unicode)
                for(const auto& space:to_unicode->spaces)supported(space.low.size()==2u);
            Obj descendants=object.getKey("/DescendantFonts"); need(descendants.isArray() && descendants.getArrayNItems()==1);
            metrics=descendants.getArrayItem(0); need(metrics.isDictionary());
            Obj sub=metrics.getKey("/Subtype"); supported(sub.isName() && (sub.getName()=="/CIDFontType0" || sub.getName()=="/CIDFontType2"));
            auto collection=metrics.getKey("/CIDSystemInfo");
            if(!direct_identity)encoding_map.emplace(encoding,cmap::role::encoding,font_bytes,collection);
            owner=adobe_collection(collection);
            supported(outlines || has_cmap || owner);
            default_width=1000; Obj dw=metrics.getKey("/DW"); if (!dw.isNull()) default_width=number(dw);
            Obj w=metrics.getKey("/W");
            if (!w.isNull()) {
                need(w.isArray()); supported(w.getArrayNItems()<=65536);
                for (int i=0;i<w.getArrayNItems();) {
                    unsigned first=cid_code(w.getArrayItem(i++)); need(i<w.getArrayNItems()); Obj next=w.getArrayItem(i++);
                    if (next.isArray()) {
                        supported(next.getArrayNItems()<=65536);
                        for (int j=0;j<next.getArrayNItems();++j) { need(first+static_cast<unsigned>(j)<=65535u); put_width(first+static_cast<unsigned>(j),number(next.getArrayItem(j))); }
                    } else {
                        unsigned last=cid_code(next); need(first<=last && i<w.getArrayNItems()); double n=number(w.getArrayItem(i++));
                        for (unsigned j=first;j<=last;++j) put_width(j,n);
                    }
                }
            }
        } else {
            if(to_unicode)for(const auto& space:to_unicode->spaces)supported(space.low.size()==1u);
            Obj encoding=object.getKey("/Encoding"), diff=Obj::newNull();
            Obj descriptor=object.getKey("/FontDescriptor");
            if(!descriptor.isNull()) {
                need(descriptor.isDictionary());
                Obj missing=descriptor.getKey("/MissingWidth");
                if(!missing.isNull())default_width=number(missing);
            }
            if(type=="/TrueType" && !descriptor.isNull()) {
                auto flags=descriptor.getKey("/Flags");
                constexpr int symbol_flag=4,nonsymbol_flag=32;
                if(outlines) {
                    need(flags.isInteger() && flags.getIntValue()>=0);
                    const auto kind=flags.getIntValue()&(symbol_flag|nonsymbol_flag);
                    need(kind!=(symbol_flag|nonsymbol_flag));
                    supported(kind!=0);
                }
                // Symbolic overrides Encoding, including Differences. Without
                // Encoding the same byte lookup applies (§9.6.6.4).
                symbolic=encoding.isNull() || (flags.isInteger() && (flags.getIntValue()&symbol_flag));
                if(symbolic) {
                    supported(outlines || has_cmap);
                    encoding=Obj::newNull();
                }
            }
            if (encoding.isDictionary()) { diff=encoding.getKey("/Differences"); encoding=encoding.getKey("/BaseEncoding"); }
            if (!encoding.isNull()) { need(encoding.isName()); supported(has_cmap || encoding.getName()=="/WinAnsiEncoding" || encoding.getName()=="/StandardEncoding"); ansi=encoding.getName()=="/WinAnsiEncoding"; standard=encoding.getName()=="/StandardEncoding"; }
            if (!diff.isNull()) {
                need(diff.isArray()); supported(diff.getArrayNItems()<=512);
                for(int i=0;i<diff.getArrayNItems();) {
                    unsigned code=cid_code(diff.getArrayItem(i++));
                    need(code<=255u && i<diff.getArrayNItems() && diff.getArrayItem(i).isName());
                    while(i<diff.getArrayNItems() && diff.getArrayItem(i).isName()) {
                        need(code<=255u);
                        auto name=diff.getArrayItem(i++).getName();
                        need(name.size()>1u);
                        supported(name.size()<=128u);
                        auto entry=resolve_glyph_name(name.substr(1u));
                        const size_t bytes=entry.name.size()+entry.text.size();
                        supported(bytes<=byte_limit-font_bytes);
#ifdef QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST
                        quantapdf_source_stage_oom_arm(19u);
#endif
                        need(differences.emplace(code++,std::move(entry)).second);
                        font_bytes+=bytes;
                    }
                }
            }
            Obj name=object.getKey("/BaseFont");
            if (!symbolic && name.isName()) {
                static const char *names[]={"/Helvetica","/Helvetica-Bold","/Helvetica-Oblique","/Helvetica-BoldOblique","/Times-Roman","/Times-Bold","/Times-Italic","/Times-BoldItalic","/Courier","/Courier-Bold","/Courier-Oblique","/Courier-BoldOblique"};
                static constexpr quantapdf_composer_font fonts[]={QUANTAPDF_COMPOSER_FONT_HELVETICA,QUANTAPDF_COMPOSER_FONT_HELVETICA_BOLD,QUANTAPDF_COMPOSER_FONT_HELVETICA_OBLIQUE,QUANTAPDF_COMPOSER_FONT_HELVETICA_BOLD_OBLIQUE,QUANTAPDF_COMPOSER_FONT_TIMES_ROMAN,QUANTAPDF_COMPOSER_FONT_TIMES_BOLD,QUANTAPDF_COMPOSER_FONT_TIMES_ITALIC,QUANTAPDF_COMPOSER_FONT_TIMES_BOLD_ITALIC,QUANTAPDF_COMPOSER_FONT_COURIER,QUANTAPDF_COMPOSER_FONT_COURIER_BOLD,QUANTAPDF_COMPOSER_FONT_COURIER_OBLIQUE,QUANTAPDF_COMPOSER_FONT_COURIER_BOLD_OBLIQUE};
                for(size_t i=0;i<12u;++i) if(name.getName()==names[i]) { base14=true; base=fonts[i]; }
                if (!has_cmap) supported(name.getName()!="/Symbol" && name.getName()!="/ZapfDingbats");
            }
            supported(symbolic || has_cmap || !encoding.isNull() || base14);
            Obj ws=object.getKey("/Widths");
            if(outlines)supported(type=="/TrueType" && (symbolic || ansi));
            if(outlines || !ws.isNull()) {
                need(ws.isArray());
                const auto count=static_cast<unsigned>(ws.getArrayNItems());
                supported(count<=256u);
                const auto first=cid_code(object.getKey("/FirstChar"));
                need(first+count<=256u);
                if(outlines)need(count>0u && first+count-1u==cid_code(object.getKey("/LastChar")));
                for(unsigned i=0u;i<count;++i)put_width(first+i,number(ws.getArrayItem(static_cast<int>(i))));
            }
        }
        need(default_width>=0);
        if (geometry) {
            Obj descriptor=metrics.getKey("/FontDescriptor");
            if (descriptor.isNull()) {
                supported(base14);
                quantapdf::detail::base14_vertical_metrics(base,&ascent,&descent);
            } else {
                need(descriptor.isDictionary());
                Obj a=descriptor.getKey("/Ascent"), d=descriptor.getKey("/Descent");
                supported(!a.isNull() && !d.isNull());
                ascent=number(a); descent=number(d);
            }
            need(ascent>descent);
        }
        if(outlines) {
            Obj descriptor=metrics.getKey("/FontDescriptor");need(descriptor.isDictionary());
            Obj file=descriptor.getKey("/FontFile2");
            supported(descriptor.getKey("/FontFile").isNull() && descriptor.getKey("/FontFile3").isNull());
#ifdef _WIN32
            if(owner) {
                auto name=metrics.getKey("/BaseFont");
                if(name.isName()) {
                    auto value=name.getName().substr(1);
                    if(value.size()>7 && value[6]=='+' && value.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ")==6)
                        value.erase(0,7);
                    bold=value.ends_with("-Bold") || value.ends_with(",Bold");
                    if(bold)value.resize(value.size()-5u);
                    else if(value.ends_with("-Regular"))value.resize(value.size()-8u);
                    if(value.size()<=124u)family=std::move(value);
                }
            }
            if(file.isNull() && owner) {
                // An unembedded CID font has no usable physical GID space.
                // Resolve each CID against installed Unicode outlines at show time.
                auto map=metrics.getKey("/CIDToGIDMap");
                supported(map.isNull() || map.isNameAndEquals("/Identity"));
                return;
            }
#endif
            if(cid)supported(metrics.getKey("/Subtype").isNameAndEquals("/CIDFontType2"));
            supported(file.isStream());
            Obj length=file.getDict().getKey("/Length1");
            need(length.isInteger() && length.getIntValue()>0);
            supported(length.getIntValue()<=2*1024*1024);
            outline_bytes=decode(file,2u*1024u*1024u);
            need(static_cast<size_t>(length.getIntValue())==outline_bytes.size());
            using quantapdf::detail::ttf_mapping;
            const auto mapping=cid?ttf_mapping::pdf_cid:
                symbolic?ttf_mapping::pdf_symbolic:ttf_mapping::pdf_winansi;
            const auto status=quantapdf::detail::ttf_font_face::parse(
                reinterpret_cast<const unsigned char*>(outline_bytes.data()),outline_bytes.size(),&outline_face,
                mapping);
            need(status==QUANTAPDF_OK,status);
            if(!cid)glyph_ids.resize(256u);
        }
        // A missing entry in an explicit CIDToGIDMap selects the notdef
        // width for an embedded Encoding, including during text observation.
        if(cid && (outlines || (encoding_map && metrics.getKey("/Subtype").isNameAndEquals("/CIDFontType2")))) {
            Obj map=metrics.getKey("/CIDToGIDMap");
            if(!map.isNull() && !map.isNameAndEquals("/Identity")) {
                supported(map.isStream());const auto bytes=decode(map,131072u);need(bytes.size()%2u==0u);
                for(size_t i=0u;i<bytes.size();i+=2u)
                    glyph_ids.push_back(static_cast<uint16_t>(
                        static_cast<unsigned char>(bytes[i])*256u+static_cast<unsigned char>(bytes[i+1u])));
                supported(!glyph_ids.empty());
            }
        }
    }
    static unsigned cid_code(Obj v) { need(v.isInteger() && v.getIntValue()>=0 && v.getIntValue()<=65535); return static_cast<unsigned>(v.getIntValue()); }
    void put_width(unsigned c,double n) { need(n>=0); need(widths.emplace(c,n).second); }
    std::string_view next_code(std::string_view bytes) const
    {
        if(encoding_map)return encoding_map->next_code(bytes);
        const size_t width=cid?2u:1u;
        need(bytes.size()>=width);
        return bytes.substr(0,width);
    }
    bool has_cid_glyph(unsigned id) const
    {
        if(!glyph_ids.empty() && id>=glyph_ids.size())return false;
        const unsigned gid=glyph_ids.empty()?id:glyph_ids[id];
        return (outline_bytes.empty() || gid<outline_face.num_glyphs) && (gid!=0u || id==0u);
    }
#ifdef _WIN32
    bool missing_mapping(unsigned id) const
    {
        // Only an absent entry or a zero GID is a missing mapping. An
        // invalid nonzero GID or a broken outline must never trigger lookup.
        return owner && id && !glyph_ids.empty() && (id>=glyph_ids.size() || !glyph_ids[id]);
    }
#endif
    std::string_view glyph_name(unsigned code) const
    {
        if(auto it=differences.find(code);it!=differences.end())return it->second.name;
        if(code<32u)return {};
        return quantapdf::detail::latin_glyphs[winansi_metric_code(code)-32u].name;
    }
    uint16_t unicode_glyph(unsigned code) const
    {
        auto it=differences.find(code);
        const unsigned cp=it==differences.end()?winansi(code):it->second.scalar;
        return cp?outline_face.glyph_for(cp):0u;
    }
    void resolve_post(unsigned missing)
    {
        // PDF §9.6.6.4 requires exact post names on a Unicode cmap miss.
        // Complete the byte map in one pass. The temporary keys borrow
        // immutable difference names or the static WinAnsi table.
        std::map<std::string_view,uint16_t> wanted;
        for(unsigned i=0;i<256u;++i) {
            const auto name=glyph_name(i);
            if(name.empty() || glyph_ids[i])continue;
            if(i!=missing)glyph_ids[i]=unicode_glyph(i);
            if(!glyph_ids[i])wanted.emplace(name,0u);
        }
#ifdef QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST
        quantapdf_source_stage_oom_arm(20u);
#endif
        const auto status=outline_face.post_glyphs(wanted);
        need(status==QUANTAPDF_OK,status);
        for(unsigned i=0;i<256u;++i) {
            if(glyph_ids[i])continue;
            if(auto it=wanted.find(glyph_name(i));it!=wanted.end())glyph_ids[i]=it->second;
        }
        post_resolved=true;
    }
    uint16_t glyph_id(unsigned code)
    {
        if(cid) {
            supported(has_cid_glyph(code));
            return glyph_ids.empty()?static_cast<uint16_t>(code):glyph_ids[code];
        }
        // The byte selects the PDF width even if the embedded cmap uses
        // a private symbol range or WinAnsi maps it to another value.
        auto& gid=glyph_ids[code];
        if(gid==0u) {
            if(symbolic)gid=outline_face.glyph_for(code);
            else if(!post_resolved) {
                gid=unicode_glyph(code);
                if(!gid)resolve_post(code);
            }
            supported(gid!=0u);
        }
        return gid;
    }
    struct selection {
        quantapdf::detail::ttf_font_face *face;
        uint16_t gid;
        unsigned slot;
    };
#ifdef _WIN32
    selection installed(unsigned code,quantapdf::detail::installed_cjk_fonts& fonts)
    {
        const auto values=owner->unicode(code);
        supported(values.size()==1 && values.front()!=0xfffdu);
        const std::string_view regional=owner==&cjk::GB1?"Microsoft YaHei":
            owner==&cjk::CNS1?"Microsoft JhengHei":owner==&cjk::Japan1?"Yu Gothic":"Malgun Gothic";
        const std::string_view candidates[]={family,regional};
        for(unsigned i=0;i<2u;++i) {
            if(candidates[i].empty() || (i && candidates[i]==candidates[0]))continue;
            quantapdf::detail::ttf_font_face *face=nullptr;
            const auto status=fonts.find(candidates[i],bold,face);
            need(status==QUANTAPDF_OK,status);
            if(face)if(auto gid=face->glyph_for(values.front()))return {face,gid,i+1u};
        }
        throw failure{QUANTAPDF_ERROR_UNSUPPORTED};
    }
#endif
    // O(log G) lookup among this font's G retained outlines. The caller
    // consumes the view before either its scratch or the projection expires.
    std::span<const contour> contours_for(selection selected,size_t& remaining,
                                          std::vector<contour>& scratch)
    {
        const unsigned key=(selected.slot<<16u)|selected.gid;
        auto it=outlines_by_gid.lower_bound(key);
        if(it!=outlines_by_gid.end() && it->first==key)return it->second;
#ifdef QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST
        quantapdf_source_stage_oom_arm(17u);
#endif
        const auto status=selected.face->outline_for(selected.gid,&scratch);
        need(status==QUANTAPDF_OK,status);
        // Only successfully decoded design-space outlines are reusable.
        // An uncached glyph still follows the same paint and quota path.
        size_t points=0u;
        for(const auto& path:scratch)points+=path.size();
        if(points==0u)points=1u;
        if(points>remaining)return scratch;
#ifdef QUANTAPDF_NATIVE_SOURCE_STAGE_OOM_TEST
        quantapdf_source_stage_oom_arm(18u);
#endif
        it=outlines_by_gid.emplace_hint(it,key,std::move(scratch));
        remaining-=points;
        return it->second;
    }
    // Text observes the mapped CID even if the embedded glyph is absent
    // and a different CID has to supply the outline and advance.
    struct character_ids {unsigned mapped,display;};
    character_ids character_id(std::string_view bytes) const
    {
        const auto raw=code_value(bytes);
        if(!encoding_map)return {raw,raw};
        const auto& map=*encoding_map;
        const auto it=map.cids.find(bytes);
        unsigned id=0;
        if(it!=map.cids.end())id=it->second;
        else if(map.identity)id=raw;
        else if(map.predefined)id=map.predefined->lookup(raw);
        if((id || it!=map.cids.end() || map.identity) && has_cid_glyph(id))return {id,id};
        // ISO 32000-1 §9.7.6.3 uses a notdef mapping, then the font's CID 0.
        const auto missing=map.notdef.find(bytes);
#ifdef _WIN32
        if(missing==map.notdef.end() && missing_mapping(id))return {id,id};
#endif
        unsigned replacement=0;
        if(missing!=map.notdef.end())replacement=missing->second;
        else if(map.predefined && raw<32u)replacement=map.predefined->control_notdef;
        return {id,has_cid_glyph(replacement)?replacement:0u};
    }
    std::string text(std::string_view bytes,unsigned c) const
    {
        if (to_unicode) {
            auto it=to_unicode->values.find(bytes);
            if(it!=to_unicode->values.end())return it->second;
            need(to_unicode->in_space(bytes));
            if(to_unicode->ucs2)return collection_text(*to_unicode->ucs2,code_value(bytes));
            // Missing mapping is unknown Unicode, including an unmapped
            // continuation glyph in a Composer cluster. Never infer from CID.
            return "\xef\xbf\xbd";
        }
        // Only known Adobe collections are admitted without ToUnicode.
        // ISO 32000-1 §9.10.2 maps through the collection's UCS2 CMap.
        if(cid)return collection_text(*owner,c);
        if(auto it=differences.find(c);it!=differences.end()) {
            supported(!it->second.text.empty());
            return it->second.text;
        }
        std::string result;
        if (!ansi) { supported(c>=32u && c<=126u); utf8(result,c==39u?0x2019u:c==96u?0x2018u:c); }
        else utf8(result,winansi(c));
        return result;
    }
    double advance(unsigned c) const
    {
        auto it=widths.find(c); if(it!=widths.end()) return it->second;
        if(base14) {
            supported(ansi || standard);
            unsigned metric=ansi?winansi_metric_code(c):c==39u?146u:c==96u?145u:c;
            if(auto changed=differences.find(c);changed!=differences.end()) {
                metric=changed->second.metric;
                supported(metric!=0u);
            }
            return quantapdf::detail::base14_glyph_width(static_cast<unsigned char>(metric),base);
        }
        return default_width;
    }
};
using matrix=std::array<double,6>;
constexpr matrix identity={1,0,0,1,0,0};
matrix concat(matrix const& p,matrix const& c)
{
    matrix r={p[0]*c[0]+p[2]*c[1],p[1]*c[0]+p[3]*c[1],p[0]*c[2]+p[2]*c[3],p[1]*c[2]+p[3]*c[3],p[0]*c[4]+p[2]*c[5]+p[4],p[1]*c[4]+p[3]*c[5]+p[5]};
    for(double v:r) need(std::isfinite(v));
    return r;
}
matrix read_matrix(Obj v)
{ if(v.isNull()) return identity; need(v.isArray() && v.getArrayNItems()==6); matrix r; for(int i=0;i<6;++i) r[static_cast<size_t>(i)]=number(v.getArrayItem(i)); return r; }
// For horizontal writing the text matrix is the line matrix followed by
// a single text-space translation. Accumulate advances before applying the
// two linear transforms so each glyph position is independent of Tj grouping.
struct text_position {
    matrix line=identity;
    double offset=0;
    void advance(double distance)
    {
        offset+=distance;
        need(std::isfinite(offset) && std::isfinite(line[0]*offset+line[4]) &&
            std::isfinite(line[1]*offset+line[5]));
    }
};
struct graphics {
    matrix ctm=identity;
    /* Source Clip and alpha-group identities follow the PDF graphics-state stack. */
    quantapdf_composer_clip_id clip_id=0u,mask_clip_id=0u;
    font *face=nullptr;
    double size=0, character=0, word=0, scale=1, leading=0, rise=0;
    quantapdf::detail::device_color fill;
    double opacity=1;
    quantapdf_composer_blend_mode blend=QUANTAPDF_COMPOSER_BLEND_NORMAL;
    bool text_knockout=true;
    // Tr 4..7 add clipping to the same four paint choices as 0..3.
    unsigned text_mode=0;
    bool fills_text() const {return (text_mode&1u)==0;}
    bool strokes_text() const {return (text_mode&3u)==1 || (text_mode&3u)==2;}
    bool clips_text() const {return text_mode>=4;}
    // A zero-size show still applies character spacing and TJ adjustments.
    bool has_outline() const {return size!=0 && text_mode!=3;}
    quantapdf::detail::source_stroke_state pen;
};
struct outline_paint_state {
    uint32_t argb;
    quantapdf_composer_clip_id clip,mask;
    double opacity;
    quantapdf_composer_blend_mode blend;
    bool operator==(const outline_paint_state&) const=default;
};
struct character_value {
    quantapdf_quad quad;
    float font_size,dx,dy;
    uint32_t codepoint,argb;
    bool break_before;
    double baseline;
    font const* face;
};
struct projection {
    QPDF parser;
    Obj page_resources;
    quantapdf_qpdf_page_geometry const *geometry;
    std::vector<character_value> characters;
    quantapdf_qpdf_paint_index* detection=nullptr;
    bool pending_break=false;
    bool outline_mode=false;
    double outline_left=0.0,outline_bottom=0.0,outline_height=0.0;
    bool outline_swap_axes=false;
    size_t remaining_glyph_bytes=glyph_payload_limit;
    size_t remaining_outline_points=outline_cache_limit;
    std::vector<quantapdf::detail::source_outline_paint> outline_paints;
    quantapdf::detail::source_mixed_callbacks source_mixed={};
    // Direct dictionaries have no ObjGen identity. Cache the handle identity
    // instead; heap ownership keeps font pointers stable across vector growth.
    std::vector<std::pair<Obj,std::unique_ptr<font>>> fonts;
    // One PDF face can mix an embedded subset, its installed family
    // and a regional substitute. Their design units and GIDs are local.
    std::map<const font*,std::map<unsigned,size_t>> retained_faces;
#ifdef _WIN32
    quantapdf::detail::installed_cjk_fonts installed_fonts;
#endif
    std::set<QPDFObjGen> active;
    size_t work=0,content_bytes=0,font_bytes=0,font_entries=0;
    std::string output;
    bool previous=false;
    double end_x=0,end_y=0,dir_x=1,dir_y=0,last_height=0;
    explicit projection(Obj resources,quantapdf_qpdf_page_geometry const *geometry=nullptr) :
        page_resources(resources),geometry(geometry)
    { parser.emptyPDF(); parser.setSuppressWarnings(true); }
    void step() { supported(++work<=1000000u); }
    void append(std::string const& value) { supported(value.size()<=byte_limit-output.size()); output+=value; }
    font *get_font(Obj object)
    {
        need(object.isDictionary());
        for (auto const& cached:fonts)
            if (cached.first.isSameObjectAs(object)) return cached.second.get();
        supported(fonts.size()<256u);
        auto decoded=std::make_unique<font>(object,geometry!=nullptr,outline_mode,font_bytes);
        const auto outline_size=decoded->outline_bytes.size()+decoded->glyph_ids.size()*sizeof(uint16_t);
        supported(outline_size<=byte_limit-font_bytes);
        font_bytes+=outline_size;
        size_t entries=decoded->widths.size()+decoded->differences.size();
        if(decoded->to_unicode)entries+=decoded->to_unicode->entries();
        if(decoded->encoding_map)entries+=decoded->encoding_map->entries();
        supported(entries<=131072u-font_entries); font_entries+=entries;
        font *result=decoded.get(); fonts.emplace_back(object,std::move(decoded));
        return result;
    }
    void content(Obj streams,Obj resources,graphics const& initial,size_t depth);
    quantapdf_point point(matrix const& m,double x,double y) const
    {
        double px=0,py=0;
        quantapdf_qpdf_pdf_point_to_public(*geometry,m[0]*x+m[2]*y+m[4],
            m[1]*x+m[3]*y+m[5],&px,&py);
        constexpr double bound=static_cast<double>(std::numeric_limits<float>::max())/8.0;
        supported(std::isfinite(px) && std::isfinite(py) && std::abs(px)<bound && std::abs(py)<bound);
        return {px,py};
    }
    // Transform vectors without subtracting translated positions. Identical
    // glyph bases must stay identical throughout a transparent text object.
    quantapdf_point direction(double x,double y) const
    {
        auto linear=*geometry;
        linear.left=linear.bottom=linear.right=linear.top=0;
        quantapdf_point result{};
        quantapdf_qpdf_pdf_point_to_public(linear,x,y,&result.x,&result.y);
        supported(std::isfinite(result.x) && std::isfinite(result.y));
        return result;
    }
    character_value cell(matrix const& m,graphics const& g,unsigned c) const
    {
        supported(g.fill.space!=device_space::unknown);
        double width=g.face->advance(c)*g.size*g.scale/1000;
        double top=g.rise+g.face->ascent*g.size/1000;
        double bottom=g.rise+g.face->descent*g.size/1000;
        character_value result={};
        result.quad={point(m,0,top),point(m,width,top),point(m,0,bottom),point(m,width,bottom)};
        const auto [dx,dy]=direction(m[0]*g.size*g.scale,m[1]*g.size*g.scale);
        double length=std::hypot(dx,dy); supported(std::isfinite(length) && length>0);
        result.dx=static_cast<float>(dx/length); result.dy=static_cast<float>(dy/length);
        double size=std::abs(g.size)*std::hypot(m[2],m[3])*geometry->user_unit;
        supported(std::isfinite(size) && size>0 && size<std::numeric_limits<float>::max()/8);
        result.font_size=static_cast<float>(size);
        if(detection) {
            result.baseline=point(m,0,g.rise).y;
            if(g.text_mode==0 && g.opacity>0 && result.dx>0 && std::abs(result.dy)<0.001 &&
               std::abs(result.quad.ul.x-result.quad.ll.x)<size*0.001 &&
               result.quad.ul.y<result.quad.ll.y)
                result.face=g.face;
        }
        auto channel=[](double n) { return static_cast<uint32_t>(std::clamp(n,0.0,1.0)*255+0.5); };
        result.argb=(channel(g.opacity)<<24)|(channel(g.fill.rgb[0])<<16)|(channel(g.fill.rgb[1])<<8)|channel(g.fill.rgb[2]);
        return result;
    }
    void emit(std::string const& value,character_value prototype)
    {
        // Validated Unicode only. All scalars in a source glyph's mapping
        // share its complete loose cell, with one source-glyph advance.
        for(size_t i=0;i<value.size();) {
            unsigned first=static_cast<unsigned char>(value[i++]);
            unsigned cp=first; size_t extra=0;
            if(first>=0xf0u) { cp=first&7u; extra=3; }
            else if(first>=0xe0u) { cp=first&15u; extra=2; }
            else if(first>=0xc0u) { cp=first&31u; extra=1; }
            need(extra<=value.size()-i);
            while(extra!=0u) { cp=(cp<<6)|(static_cast<unsigned char>(value[i++])&63u); --extra; }
            if(cp=='\r' || cp=='\n') { pending_break=true; continue; }
            supported(characters.size()<262144u);
            prototype.codepoint=cp; prototype.break_before=pending_break;
            pending_break=false; characters.push_back(prototype);
        }
    }
    void begin_outline_paint(const outline_paint_state& state,bool merge_glyph_coverage)
    {
        if(source_mixed.on_text) {
            const auto result=source_mixed.on_text(source_mixed.user,state.clip,state.mask,state.opacity,state.blend);
            need(result==QUANTAPDF_OK,result);
        }
        outline_paints.push_back({{},state.argb,merge_glyph_coverage});
        if(source_mixed.redaction)source_mixed.redaction->runs.emplace_back();
    }
    void retain_glyph(font& face,font::selection selected,unsigned code,unsigned mapped,
                      std::string_view bytes,graphics const& g,matrix const& m,
                      std::span<const font::contour> contours)
    {
        auto& page=*source_mixed.redaction;
        supported(page.remaining_glyphs>0 && !page.runs.empty());
        --page.remaining_glyphs;
        // A typographic cell can miss overhangs. Include every transformed
        // outline control point, bounding the complete quadratic curves.
        auto origin=point(m,0,g.rise);
        auto horizontal=direction(m[0]*g.size*g.scale,m[1]*g.size*g.scale);
        auto down=direction(-m[2]*g.size,-m[3]*g.size);
        quantapdf_rect ink{origin.x,origin.y,origin.x,origin.y};
        auto extend=[&](quantapdf_point p) {
            ink.x0=std::min(ink.x0,p.x);ink.y0=std::min(ink.y0,p.y);
            ink.x1=std::max(ink.x1,p.x);ink.y1=std::max(ink.y1,p.y);
        };
        const double units=selected.face->units_per_em;
        for(auto const& contour:contours)for(auto p:contour)
            extend(point(m,p.x*g.size*g.scale/units,p.y*g.size/units+g.rise));
        auto extent=ink;
        const auto quad=cell(m,g,code).quad;
        for(auto p:{quad.ul,quad.ur,quad.ll,quad.lr})extend(p);
        for(auto mask:page.regions)if(quantapdf::detail::overlaps(mask,ink))return;
        // Check the actual physical face only for glyphs that survive.
        supported(selected.face->editable_subset_allowed() && selected.gid &&
                  (!face.cid || face.to_unicode || face.owner));
        auto text=face.text(bytes,mapped);
        std::vector<uint32_t> scalars;
        auto status=quantapdf::detail::decode_utf8_codepoints(text.c_str(),&scalars);
        need(status==QUANTAPDF_OK,status);
        supported(scalars.size()==1 && scalars[0]>=32 && scalars[0]!=0xfffd &&
                  text.find('\0')==std::string::npos &&
                  (!contours.empty() || scalars[0]==32 || scalars[0]==0xa0 || scalars[0]==0x3000));
        auto [at,new_face]=retained_faces[&face].emplace(selected.slot,page.faces.size());
        auto metric=[&](double n) {
            const double value=std::round(n*units/1000.0);
            supported(value>=INT16_MIN && value<=INT16_MAX);
            return static_cast<int16_t>(value);
        };
        if(new_face)page.faces.push_back({selected.face->units_per_em,selected.face->fs_type,
            metric(face.ascent),metric(face.descent),{},{}});
        auto& font=page.faces[at->second];
        // Two CIDs can refer to the same outline with different advances.
        const double width=std::round(face.advance(code)*units/1000.0);
        supported(width>=0 && width<=UINT16_MAX);
        const auto key=std::make_tuple(selected.gid,scalars.front(),uint16_t(width));
        auto [id,inserted]=font.ids.try_emplace(key,0);
        if(inserted) {
            supported(font.glyphs.size()<UINT16_MAX-1u);
            for(auto const& contour:contours) {
                supported(contour.size()<=page.remaining_points);
                page.remaining_points-=contour.size();
            }
            font.glyphs.push_back({{contours.begin(),contours.end()},uint16_t(width),scalars.front()});
            id->second=uint16_t(font.glyphs.size());
        }
        quantapdf_composer_glyph glyph{};
        glyph.glyph_id=id->second;
        glyph.unicode_length=uint32_t(text.size());
        const quantapdf_affine_transform transform{horizontal.x,horizontal.y,
            down.x,down.y,origin.x,origin.y};
        page.runs.back().push_back({extent,transform,quantapdf_composer_font_id(at->second+1u),
                                    glyph,std::move(text)});
    }
    quantapdf::detail::source_outline_glyph outline(font& face,unsigned code,
        graphics const& g,matrix const& m,unsigned mapped,std::string_view bytes)
    {
        std::vector<font::contour> scratch;
        font::selection selected;
#ifdef _WIN32
        if(face.owner && (face.outline_bytes.empty() || face.missing_mapping(code)))
            selected=face.installed(code,installed_fonts);
        else
#endif
            selected={&face.outline_face,face.glyph_id(code),0u};
        const auto contours=face.contours_for(selected,remaining_outline_points,scratch);
        if(source_mixed.redaction)retain_glyph(face,selected,code,mapped,bytes,g,m,contours);
        using point=quantapdf::detail::ttf_outline_point;
        quantapdf::detail::source_outline_glyph glyph;
        auto transform=[&](point p) {
            const double x=p.x*g.size*g.scale/selected.face->units_per_em;
            const double y=p.y*g.size/selected.face->units_per_em+g.rise;
            const double px=m[0]*x+m[2]*y+(m[4]-outline_left);
            const double py=outline_height-(m[1]*x+m[3]*y+(m[5]-outline_bottom));
            supported(std::isfinite(px)&&std::isfinite(py)&&std::abs(px)<=1000000.0&&std::abs(py)<=1000000.0);
            return quantapdf_point{px,py};
        };
        auto append=[&](quantapdf_composer_path_command c) {
            supported(remaining_glyph_bytes>=sizeof(c));
            remaining_glyph_bytes-=sizeof(c);
            glyph.commands.push_back(c);
        };
        auto midpoint=[](point a,point b) {return point{(a.x+b.x)/2,(a.y+b.y)/2,true};};
        const auto interpolate=[](quantapdf_point a,quantapdf_point b,double t) {
            return quantapdf_point{std::lerp(a.x,b.x,t),std::lerp(a.y,b.y,t)};
        };
        auto cubic=[&](quantapdf_point a,quantapdf_point q,quantapdf_point b) {
            quantapdf_composer_path_command c{};c.kind=QUANTAPDF_COMPOSER_PATH_CUBIC_TO;
            c.point1=interpolate(a,q,2.0/3.0);
            c.point2=interpolate(b,q,2.0/3.0);
            c.point3=b;append(c);
        };
        auto quadratic=[&](quantapdf_point a,quantapdf_point q,quantapdf_point b) {
            // Shear and rotation change the extrema. Split in page space
            // along the final scan axis before elevating each piece to cubic.
            const double av=outline_swap_axes?a.x:a.y;
            const double qv=outline_swap_axes?q.x:q.y;
            const double bv=outline_swap_axes?b.x:b.y;
            if(qv<std::min(av,bv) || qv>std::max(av,bv)) {
                const double t=(qv-av)/((qv-av)+(qv-bv));
                auto u=interpolate(a,q,t);
                auto v=interpolate(q,b,t);
                const auto p=interpolate(u,v,t);
                // At the exact extremum the incident controls share its
                // ordinate. Retain that equality through cubic conversion.
                if(outline_swap_axes)u.x=v.x=p.x;
                else u.y=v.y=p.y;
                cubic(a,u,p);cubic(p,v,b);
            } else cubic(a,q,b);
        };
        for(const auto& contour:contours) {
            // Walk the closed ring without modifying or copying cached points.
            // Between two off-curve ends the first on-curve point is implicit.
            size_t i=0u,limit=contour.size();
            point first;
            if(contour.front().on_curve)first=contour[i++];
            else if(contour.back().on_curve)first=contour[--limit];
            else first=midpoint(contour.back(),contour.front());
            auto at=[&](size_t j) {return j==limit?first:contour[j];};
            quantapdf_composer_path_command move{};move.kind=QUANTAPDF_COMPOSER_PATH_MOVE_TO;
            move.point1=transform(first);append(move);point current=first;
            while(i<=limit) {
                const point next=at(i++);
                if(next.on_curve) {
                    if(current.x!=next.x || current.y!=next.y) {
                        quantapdf_composer_path_command line{};line.kind=QUANTAPDF_COMPOSER_PATH_LINE_TO;
                        line.point1=transform(next);append(line);
                    }
                    current=next;
                } else {
                    const point following=at(i);
                    const point end=following.on_curve?following:midpoint(next,following);
                    quadratic(transform(current),transform(next),transform(end));
                    current=end;
                    if(following.on_curve)++i;
                }
            }
            quantapdf_composer_path_command close{};close.kind=QUANTAPDF_COMPOSER_PATH_CLOSE;append(close);
        }
        return glyph;
    }
    template<class Emit>
    void show(std::string const& bytes,graphics const& g,text_position& text,Emit&& emit_outline)
    {
        need(g.face!=nullptr);
        if(bytes.empty())return;
        if(source_mixed.redaction)supported(g.text_mode==0 || g.text_mode==3);
        const auto base=concat(g.ctm,text.line);
        const bool draw=outline_mode && g.has_outline();
        if(draw || geometry) {
            const double determinant=base[0]*base[3]-base[1]*base[2];
            supported(g.size!=0 && g.scale!=0 && std::isfinite(determinant) && determinant!=0);
        }
        std::string_view remaining=bytes;
        while(!remaining.empty()) {
            step();
            const auto source=g.face->next_code(remaining);
            remaining.remove_prefix(source.size());
            const auto [mapped,c]=g.face->character_id(source);
            const matrix m=concat(base,matrix{1,0,0,1,text.offset,0});
            const double distance=(g.face->advance(c)*g.size/1000.0+g.character+
                (source==" "?g.word:0))*g.scale;
            text.advance(distance);
            if(outline_mode) {
                if(draw && !(source_mixed.redaction && g.opacity==0)) {
                    auto glyph=outline(*g.face,c,g,m,mapped,source);
                    if(!glyph.commands.empty())emit_outline(std::move(glyph));
                }
                continue;
            }
            const auto value=g.face->text(source,mapped);
            double x=m[4]+m[2]*g.rise,y=m[5]+m[3]*g.rise;
            need(std::isfinite(x) && std::isfinite(y));
            double len=std::hypot(m[0],m[1]); need(std::isfinite(len) && len>0);
            // The baseline follows the signed advance, including reflected
            // text. Use the same direction for word gaps and text cells.
            const double direction=(g.size<0)!=(g.scale<0)?-1.0:1.0;
            double dx=direction*m[0]/len,dy=direction*m[1]/len,height=std::abs(g.size)*std::hypot(m[2],m[3]);
            need(std::isfinite(height));
            character_value current={};
            if(geometry) current=cell(m,g,c);
            if(previous && !output.empty()) {
                double cross=std::abs((x-end_x)*dir_y-(y-end_y)*dir_x);
                double along=(x-end_x)*dir_x+(y-end_y)*dir_y;
                double unit=std::max(height,last_height);
                if(dx*dir_x+dy*dir_y<0.95 || cross>std::max(0.1,unit*0.5)) { if(output.back()!='\n' && output.back()!='\r') { append("\r\n"); pending_break=true; } }
                else if(along>std::max(0.1,unit*0.2) && output.back()!=' ' && output.back()!='\n' && !value.empty() && value.front()!=' ') {
                    append(" ");
                    if(geometry && !characters.empty()) {
                        auto gap=characters.back();
                        gap.quad={gap.quad.ur,current.quad.ul,gap.quad.lr,current.quad.ll};
                        emit(" ",gap);
                    }
                }
            }
            append(value);
            if(geometry) emit(value,current);
            end_x=x+m[0]*distance; end_y=y+m[1]*distance; need(std::isfinite(end_x) && std::isfinite(end_y));
            previous=true; dir_x=dx; dir_y=dy; last_height=height;
        }
    }
    void draw(Obj object,graphics g,size_t depth)
    {
        step(); need(object.isStream()); auto d=object.getDict(); Obj type=d.getKey("/Subtype"); need(type.isName());
        if(type.getName()=="/Image") return;
        supported(type.getName()=="/Form" && depth<max_form_depth); need(active.insert(object.getObjGen()).second);
        Obj own=d.getKey("/Resources"); need(own.isNull() || own.isDictionary());
        g.ctm=concat(g.ctm,read_matrix(d.getKey("/Matrix")));
        auto scope=own.isNull()?page_resources:own;
        if(detection)detection->enter(scope);
        content(object,scope,g,depth+1u);
        if(detection)detection->leave();
        active.erase(object.getObjGen());
    }
};
class reader final : public Obj::ParserCallbacks {
public:
    reader(projection& p,Obj resources,graphics initial,size_t depth,
           std::vector<graphics> saved={}) : p(p),resources(resources),g(std::move(initial)),depth(depth),stack(std::move(saved)) {}
    void contentSize(size_t size) override
    {
        if(!p.outline_mode)return; // Extraction charged these bytes in projection::content.
        supported(size<=byte_limit-p.content_bytes);
        p.content_bytes+=size;
        const auto status=p.source_mixed.on_form_size(p.source_mixed.user,size);
        need(status==QUANTAPDF_OK,status);
    }
    void draw_form(Obj form)
    {
        // Only the active chain detects cycles. Siblings may draw the same
        // stream repeatedly with different matrices, colors or selected fonts.
        const auto id=form.getObjGen();
        need(p.active.insert(id).second);
        supported(depth<max_form_depth);
        auto initial=g;
        // Legacy Forms without Resources use the page's effective
        // dictionary, even if invoked from a Form with its own names.
        auto scope=p.page_resources;
        const auto status=p.source_mixed.on_form(p.source_mixed.user,form.getDict(),
            scope,initial.ctm,initial.clip_id);
        need(status==QUANTAPDF_OK,status);
        reader child(p,scope,std::move(initial),depth+1u);
        auto index=p.source_mixed.form_index;
        if(index)index->enter(scope);
        form.parseAsContents(&child);
        if(index)index->leave();
        p.active.erase(id);
    }
    void count(size_t n) { need(args.size()==n); }
    void inside() { need(in_text); }
    void move(double x,double y) { inside(); text={concat(text.line,matrix{1,0,0,1,x,y})}; }
    outline_paint_state fill_state() const
    {
        return {g.fill.argb(),g.clip_id,g.mask_clip_id,g.opacity,g.blend};
    }
    bool transparent_text() const
    {
        return (g.fills_text() && g.opacity!=1.0) || (g.strokes_text() && g.pen.opacity!=1.0) ||
            g.blend!=QUANTAPDF_COMPOSER_BLEND_NORMAL || g.mask_clip_id!=0;
    }
    void begin_outline_show()
    {
        if(!g.has_outline() || !g.fills_text() || g.strokes_text())return;
        const auto state=fill_state();
        // Adjacent matching fills can resolve their union in one glyph mask.
        const bool merge=object_knockout && transparent_text();
        if(merge && merged_fill==state)return;
        merged_fill.reset();
        if(merge)merged_fill=state;
        needs_knockout|=merge;
        p.begin_outline_paint(state,merge);
        ++text_paints;
    }
    void paint_glyph(quantapdf::detail::source_outline_glyph glyph)
    {
        if(g.clips_text())
            text_clip.insert(text_clip.end(),glyph.commands.begin(),glyph.commands.end());
        if(!g.strokes_text()) {
            if(g.fills_text())p.outline_paints.back().glyphs.push_back(std::move(glyph));
            return;
        }
        merged_fill.reset();
        // PDF 9.3.6 interleaves fill and stroke for each glyph, even within TJ.
        if(g.fills_text()) {
            p.begin_outline_paint(fill_state(),false);
            p.outline_paints.back().glyphs.push_back(glyph);
        }
        const auto status=p.source_mixed.on_text_stroke(p.source_mixed.user,
            std::move(glyph.commands),g.ctm,g.pen,g.clip_id,g.mask_clip_id,g.blend);
        need(status==QUANTAPDF_OK,status);
        text_paints+=g.fills_text()?2u:1u;
        // PDF 11.7.4.4 applies to a combined glyph even with TK false.
        // With TK true the containing text group already covers both paints.
        if(transparent_text()) {
            if(object_knockout)needs_knockout=true;
            else if(g.fills_text())p.source_mixed.on_knockout(p.source_mixed.user,2u);
        }
    }
    void show(Obj v,bool begin_paint=true) { inside(); need(v.isString());
        if(p.outline_mode && begin_paint)begin_outline_show();
        p.show(v.getStringValue(),g,text,[this](auto&& glyph){paint_glyph(std::move(glyph));}); }
    void end_text()
    {
        inside();
        if(needs_knockout && text_paints>1u)
            p.source_mixed.on_knockout(p.source_mixed.user,text_paints);
        // All clipping shows in one text object are subpaths of a single
        // nonzero path. No show in this object sees the resulting Clip.
        if(!text_clip.empty()) {
            const auto status=p.source_mixed.on_text_clip(p.source_mixed.user,std::move(text_clip),g.clip_id);
            need(status==QUANTAPDF_OK,status);
            text_clip.clear();
        }
        in_text=false;
    }
    Obj resource(char const *category,Obj name) { need(name.isName() && resources.isDictionary()); Obj dict=resources.getKey(category); need(dict.isDictionary()); return dict.getKey(name.getName()); }
    void handleObject(Obj object) override
    {
        consume(object);
        if(p.detection)p.detection->observe(object,p.characters.size());
        // The page reader already observes the depth-zero token stream.
        if(depth && p.source_mixed.form_index)
            p.source_mixed.form_index->observe(object,p.source_mixed.paint_count(p.source_mixed.user));
    }
    void consume(Obj& object)
    {
        p.step();
        if(inline_image) {
            if(inline_image->consume(object)) {
                if(p.outline_mode) {
                    QPDF scratch;
                    draw_image(inline_image->stream(scratch,resources));
                }
                inline_image.reset();
            }
            return;
        }
        need(!object.isInlineImage());
        if(!object.isOperator()) { supported(args.size()<64u); args.push_back(object); return; }
        auto op=object.getOperatorValue();
        if(op=="BI") {
            count(0);need(!in_text && !pending_clip);
            if(p.outline_mode)boundary();
            inline_image.emplace();
            return;
        }
        need(op!="ID" && op!="EI");
        const bool fill_color=quantapdf::detail::fill_color_operator(op);
        const bool color_op=fill_color || quantapdf::detail::stroke_color_operator(op);
        if(p.outline_mode) {
            if(pending_clip)supported(op=="n");
            static const char *allowed[]={"q","Q","cm","BT","ET","Tf","Tc","Tw","Tz","TL","Ts","Tr","Tm","Td","TD","T*","Tj","TJ","'","\"","m","l","c","v","y","h","re","f","f*","F","n","Do","W","W*","gs",
                "w","J","j","M","d","S","s","B","B*","b","b*"};
            supported(color_op || std::any_of(std::begin(allowed),std::end(allowed),[&](const char *s){return op==s;}));
        }
        const bool fill_path=op=="f" || op=="f*" || op=="F" ||
            op=="B" || op=="B*" || op=="b" || op=="b*";
        const bool pen_op=color_op || op=="w" ||
            op=="J" || op=="j" || op=="M" || op=="d";
        const bool path_op=op=="m" || op=="l" || op=="c" || op=="v" ||
            op=="y" || op=="h" || op=="re" || fill_path || op=="S" || op=="s" ||
            op=="n" || op=="W" || op=="W*";
        if(p.outline_mode && (path_op || pen_op)) {
            supported(!in_text || pen_op);
            path_event(op);
            pending_clip=op=="W" || op=="W*";
        }
        else if(op=="q") {
            count(0);
            if(p.outline_mode)QP_TEXT_STACK_GROW(stack);
            stack.push_back(g);
        } else if(op=="Q") {
            count(0); need(!stack.empty());
            const graphics restored=stack.back();
            need(!in_text || !g.clips_text() || restored.clips_text());
            g=restored;stack.pop_back();
        }
        else if(op=="cm") { count(6); matrix m; for(size_t i=0;i<6u;++i) m[i]=number(args[i]); g.ctm=concat(g.ctm,m); }
        else if(op=="BT") {
            count(0);need(!in_text);
            if(p.detection) {
                p.previous=false;
                p.pending_break=false;
            }
            if(p.outline_mode)boundary();
            in_text=true;object_knockout=g.text_knockout;
            text_paints=0;needs_knockout=false;merged_fill.reset();text={};
        }
        else if(op=="ET") { count(0); end_text(); }
        else if(op=="Tf") { count(2); g.face=p.get_font(resource("/Font",args[0])); g.size=number(args[1]); }
        else if(op=="Tc" || op=="Tw" || op=="Tz" || op=="TL" || op=="Ts") {
            count(1); double n=number(args[0]);
            if(op=="Tc") g.character=n; else if(op=="Tw") g.word=n; else if(op=="Tz") g.scale=n/100; else if(op=="TL") g.leading=n; else g.rise=n;
        } else if(op=="Tr") {
            count(1);need(args[0].isInteger());
            const auto mode=args[0].getIntValue();
            need(mode>=0 && mode<=7);
            if(p.outline_mode || p.detection) {
                need(!in_text || !g.clips_text() || mode>=4);
                g.text_mode=static_cast<unsigned>(mode);
            }
        } else if(op=="Tm") { count(6); inside(); text={}; for(size_t i=0;i<6u;++i) text.line[i]=number(args[i]); }
        else if(op=="Td" || op=="TD") { count(2); double x=number(args[0]),y=number(args[1]); if(op=="TD") g.leading=-y; move(x,y); }
        else if(op=="T*") { count(0); move(0,-g.leading); }
        else if(op=="Tj") { count(1); show(args[0]); }
        else if(op=="TJ") {
            count(1); inside(); need(args[0].isArray()); supported(args[0].getArrayNItems()<=100000);
            if(p.outline_mode)begin_outline_show();
            for(int i=0;i<args[0].getArrayNItems();++i) {
                p.step();
                Obj v=args[0].getArrayItem(i);
                if(v.isString())show(v,false);
                else text.advance(-number(v)*g.size*g.scale/1000.0);
            }
        } else if(op=="'" || op=="\"") {
            count(op=="'"?1u:3u); if(op=="\"") { g.word=number(args[0]); g.character=number(args[1]); } move(0,-g.leading); show(args.back());
        } else if(op=="Do" && p.outline_mode) {
            count(1);supported(!in_text);
            boundary();
            auto object=resource("/XObject",args[0]);
            need(object.isStream());
            if(object.getDict().getKey("/Subtype").isNameAndEquals("/Form"))draw_form(object);
            else draw_image(object);
        } else if(op=="Do") { count(1); p.draw(resource("/XObject",args[0]),g,depth); }
        else if(op=="gs" && p.outline_mode) {
            count(1);
            // A null destination disallows TK in the current text object.
            const auto status=p.source_mixed.on_gs(p.source_mixed.user,resources,args[0],g.ctm,
                &g.mask_clip_id,&g.opacity,&g.pen.opacity,&g.blend,in_text?nullptr:&g.text_knockout);
            need(status==QUANTAPDF_OK,status);
        } else if(op=="gs") {
            count(1); Obj state=resource("/ExtGState",args[0]); need(state.isDictionary()); Obj f=state.getKey("/Font");
            if(!f.isNull()) { need(f.isArray() && f.getArrayNItems()==2); g.face=p.get_font(f.getArrayItem(0)); g.size=number(f.getArrayItem(1)); }
            if(p.geometry) { Obj alpha=state.getKey("/ca"); if(!alpha.isNull()) g.opacity=std::clamp(number(alpha),0.0,1.0); }
        } else if(p.geometry && fill_color) {
            const auto status=quantapdf::detail::observe_fill(g.fill,resources,op,args);
            need(status==QUANTAPDF_OK,status);
        } else if(op=="BMC" || op=="BDC") {
            supported(!p.detection);
            count(op=="BMC"?1u:2u); need(args[0].isName()); supported(marked<128u); ++marked;
            if(op=="BDC") { Obj properties=args[1]; if(properties.isName()) properties=resource("/Properties",properties); need(properties.isDictionary()); supported(properties.getKey("/ActualText").isNull()); }
        } else if(op=="EMC") { count(0); need(marked>0u); --marked; }
        else {
            struct grammar { char const *name; size_t count; };
            static const grammar ignored[]={
                {"w",1},{"J",1},{"j",1},{"M",1},{"d",2},{"ri",1},{"i",1},
                {"m",2},{"l",2},{"c",6},{"v",4},{"y",4},{"h",0},{"re",4},
                {"S",0},{"s",0},{"f",0},{"F",0},{"f*",0},{"B",0},{"B*",0},{"b",0},{"b*",0},{"n",0},{"W",0},{"W*",0},
                {"CS",1},{"cs",1},{"G",1},{"g",1},{"RG",3},{"rg",3},{"K",4},{"k",4},{"sh",1},{"MP",1},{"DP",2},{"BX",0},{"EX",0}};
            bool found=false; for(auto const& spec:ignored) if(op==spec.name) { count(spec.count); found=true; break; }
            if(op=="SC" || op=="SCN" || op=="sc" || op=="scn") { need(!args.empty() && args.size()<=32u); found=true; }
            supported(found);
        }
        args.clear();
    }
    void handleEOF() override
    {
        need(!inline_image && args.empty() && stack.empty() && !in_text && marked==0u && !pending_clip);
        if(p.outline_mode)boundary();
    }
private:
    std::optional<quantapdf::detail::inline_image_reader> inline_image;
    void draw_image(Obj image)
    {
        const auto result=p.source_mixed.on_image(
            p.source_mixed.user,resources,image,g.ctm,g.fill.rgb,g.clip_id,g.mask_clip_id,g.opacity,g.blend);
        need(result==QUANTAPDF_OK,result);
    }
    void boundary()
    {
        const auto status=p.source_mixed.on_boundary(p.source_mixed.user);
        need(status==QUANTAPDF_OK,status);
    }
    void path_event(const std::string& op)
    {
        quantapdf::detail::source_text_seed state{g.ctm,g.fill,g.clip_id,g.mask_clip_id,
            g.opacity,g.blend,g.text_knockout,std::move(g.pen)};
        const auto status=p.source_mixed.on_path(p.source_mixed.user,resources,op,args,state,&g.clip_id);
        need(status==QUANTAPDF_OK,status);
        g.fill=state.fill;g.pen=std::move(state.pen);
    }
    projection& p; Obj resources; graphics g; size_t depth,marked=0; bool in_text=false;
    size_t text_paints=0;
    bool object_knockout=true,needs_knockout=false;
    std::optional<outline_paint_state> merged_fill;
    // Text/line matrices are not part of the saved graphics-state stack.
    text_position text;
    std::vector<quantapdf_composer_path_command> text_clip;
    std::vector<graphics> stack; std::vector<Obj> args;
    bool pending_clip=false;
};
void projection::content(Obj streams,Obj resources,graphics const& initial,size_t depth)
{
    std::string bytes;
    auto append_stream=[&](Obj stream) {
        step(); supported(content_bytes<byte_limit); auto part=decode(stream,byte_limit-content_bytes-1u);
        content_bytes+=part.size()+1u; bytes+=part; bytes+='\n';
    };
    if(streams.isArray()) { supported(streams.getArrayNItems()<=1024); for(int i=0;i<streams.getArrayNItems();++i) append_stream(streams.getArrayItem(i)); }
    else if(!streams.isNull()) append_stream(streams);
    Obj stream=parser.newStream(bytes); reader interpret(*this,resources,initial,depth); stream.parseAsContents(&interpret); need(!parser.anyWarnings());
}
quantapdf_rect bounds(quantapdf_quad const& q)
{
    quantapdf_rect r={q.ul.x,q.ul.y,q.ul.x,q.ul.y};
    for(auto p:{q.ur,q.ll,q.lr}) {
        r.x0=std::min(r.x0,p.x); r.y0=std::min(r.y0,p.y);
        r.x1=std::max(r.x1,p.x); r.y1=std::max(r.y1,p.y);
    }
    return r;
}
void include(quantapdf_rect& r,quantapdf_rect const& b)
{
    r.x0=std::min(r.x0,b.x0); r.y0=std::min(r.y0,b.y0);
    r.x1=std::max(r.x1,b.x1); r.y1=std::max(r.y1,b.y1);
}
// A BT/ET pair is the smallest independently editable text object. Keep
// it intact and infer continuity only between adjacent compatible objects.
void detect_paragraphs(projection& p,quantapdf_pdf_paragraph_frame** out_frames,
                       size_t* out_count,char** out_utf8)
{
    auto const& chars=p.characters;
    auto const& owners=p.detection->owners;
    need(chars.size()==owners.size(),QUANTAPDF_ERROR_BACKEND);
    std::vector<quantapdf_pdf_paragraph_frame> frames;
    std::string strings;
    font const* previous_face=nullptr;
    double last_baseline=0,margin=0;
    for(size_t first=0;first<chars.size();) {
        size_t end=first+1u;
        while(end<chars.size() && owners[end].parent==owners[first].parent &&
              owners[end].index==owners[first].index)++end;
        auto const& start=chars[first];
        const double em=start.font_size;
        double left=start.quad.ul.x,right=left;
        bool visible=false,uniform=start.face!=nullptr;
        for(size_t i=first;i<end;++i) {
            const auto& c=chars[i];
            visible|=c.codepoint>32u;
            uniform&=c.face==start.face && c.argb==start.argb &&
                c.font_size==start.font_size && c.codepoint!=0;
            left=std::min(left,c.quad.ul.x);
            right=std::max(right,c.quad.ur.x);
        }
        const double bottom=chars[end-1u].baseline;
        if(!visible || !uniform || left<0 || right<=left || right>p.geometry->public_width ||
           start.baseline<em || bottom<start.baseline || bottom>p.geometry->public_height) {
            previous_face=nullptr;
            first=end;
            continue;
        }

        quantapdf_pdf_paragraph_frame frame{};
        quantapdf_qpdf_paint_path(p.detection,first,&frame.frame.path);
        frame.frame.bounds={left,start.baseline-em,right,bottom};
        frame.font_size=start.font_size;
        frame.argb=start.argb;
        bool join=false;
        if(!frames.empty()) {
            auto const& prev=frames.back();
            const double down=(start.baseline-last_baseline)/em;
            const double gap=(left-prev.frame.bounds.x1)/em;
            const bool same_line=std::abs(down)<=0.15 && gap>=-0.05 && gap<=0.75;
            const bool next_line=down>=0.75 && down<=1.8 && std::abs(left-margin)<=1.25*em;
            join=previous_face==start.face && prev.font_size==frame.font_size &&
                prev.argb==frame.argb && (same_line || next_line);
            frame.paragraph_index=prev.paragraph_index+(join?0u:1u);
        }
        if(!join)margin=left;
        previous_face=start.face;
        last_baseline=bottom;
        frame.text_offset=strings.size();
        for(size_t i=first;i<end;++i) {
            if(i!=first && chars[i].break_before)strings+='\n';
            utf8(strings,chars[i].codepoint);
        }
        frame.text_size=strings.size()-frame.text_offset;
        strings+='\0';
        supported(frames.size()<64u*1024u*1024u/sizeof(frame));
        frames.push_back(frame);
        first=end;
    }
    if(frames.empty())return;
    const size_t bytes=frames.size()*sizeof(frames.front());
    std::unique_ptr<void,decltype(&std::free)> buffer(std::malloc(bytes),std::free);
    need(buffer!=nullptr,QUANTAPDF_ERROR_NOMEM);
    auto* text=static_cast<char*>(std::malloc(strings.size()));
    need(text!=nullptr,QUANTAPDF_ERROR_NOMEM);
    std::memcpy(text,strings.data(),strings.size());
    std::memcpy(buffer.get(),frames.data(),bytes);
    *out_frames=static_cast<quantapdf_pdf_paragraph_frame*>(buffer.release());
    *out_count=frames.size();
    *out_utf8=text;
}

void dispose_text(quantapdf_text_page *p)
{
    if(!p) return;
    std::free(p->blocks); std::free(p->lines); std::free(p->spans);
    std::free(p->chars); std::free(p->strings); std::free(p);
}
quantapdf_text_page *publish(projection const& p)
{
    std::vector<quantapdf_text_line_internal> lines;
    std::vector<quantapdf_text_span_internal> spans;
    std::vector<quantapdf_text_char_internal> chars;
    std::string strings;
    for(auto const& source:p.characters) {
        auto box=bounds(source.quad);
        bool new_line=lines.empty() || source.break_before;
        if(!new_line) new_line=source.dx*lines.back().direction_x+source.dy*lines.back().direction_y<0.95f;
        if(new_line) {
            if(!lines.empty()) lines.back().span_count=spans.size()-lines.back().first_span;
            quantapdf_text_line_internal line={}; line.bounds=box;
            line.direction_x=source.dx; line.direction_y=source.dy;
            line.first_span=spans.size(); lines.push_back(line);
        } else include(lines.back().bounds,box);
        bool new_span=new_line || std::abs(spans.back().font_size-source.font_size)>0.001f || spans.back().argb!=source.argb;
        if(new_span) {
            if(!spans.empty()) strings+='\0';
            quantapdf_text_span_internal span={}; span.bounds=box;
            span.font_size=source.font_size; span.argb=source.argb;
            span.first_char=chars.size(); span.text_offset=strings.size(); spans.push_back(span);
        } else include(spans.back().bounds,box);
        std::string value; utf8(value,source.codepoint);
        strings+=value; supported(strings.size()<=byte_limit+p.characters.size());
        auto& span=spans.back(); span.text_size+=value.size(); ++span.char_count;
        quantapdf_text_char_internal target={}; target.codepoint=source.codepoint;
        target.quad=source.quad; target.span_index=spans.size()-1u; chars.push_back(target);
    }
    strings+='\0';
    if(!lines.empty()) lines.back().span_count=spans.size()-lines.back().first_span;
    size_t retained=sizeof(quantapdf_text_page)+sizeof(quantapdf_text_block_internal)+strings.size()+
        lines.size()*sizeof(lines[0])+spans.size()*sizeof(spans[0])+chars.size()*sizeof(chars[0]);
    supported(retained<=64u*1024u*1024u);
    std::unique_ptr<quantapdf_text_page,decltype(&dispose_text)> result(
        static_cast<quantapdf_text_page *>(std::calloc(1,sizeof(quantapdf_text_page))),dispose_text);
    need(result!=nullptr,QUANTAPDF_ERROR_NOMEM);
    auto copy=[](auto const& values,auto **target) {
        if(values.empty()) return;
        *target=static_cast<std::remove_reference_t<decltype(**target)> *>(std::malloc(values.size()*sizeof(values[0])));
        need(*target!=nullptr,QUANTAPDF_ERROR_NOMEM);
        std::memcpy(*target,values.data(),values.size()*sizeof(values[0]));
    };
    copy(lines,&result->lines); copy(spans,&result->spans); copy(chars,&result->chars);
    result->strings=static_cast<char *>(std::malloc(strings.size())); need(result->strings!=nullptr,QUANTAPDF_ERROR_NOMEM);
    std::memcpy(result->strings,strings.data(),strings.size()); result->string_size=strings.size();
    result->line_count=lines.size(); result->span_count=spans.size(); result->char_count=chars.size();
    if(!lines.empty()) {
        result->blocks=static_cast<quantapdf_text_block_internal *>(std::calloc(1,sizeof(*result->blocks)));
        need(result->blocks!=nullptr,QUANTAPDF_ERROR_NOMEM);
        result->block_count=1; result->blocks[0].bounds=lines[0].bounds; result->blocks[0].line_count=lines.size();
        for(auto const& line:lines) include(result->blocks[0].bounds,line.bounds);
    }
    return result.release();
}

}
namespace quantapdf::detail {
namespace {
graphics outline_graphics(source_text_seed const& seed)
{
    graphics g;g.ctm=seed.ctm;g.clip_id=seed.clip_id;g.mask_clip_id=seed.mask_clip_id;
    g.fill=seed.fill;g.opacity=seed.opacity;g.blend=seed.blend;
    g.text_knockout=seed.text_knockout;g.pen=seed.pen;
    return g;
}
template<class F> quantapdf_status outline_result(F f)
{
    try {f();return QUANTAPDF_OK;}
    catch(failure const& e){return e.status;}
    catch(std::bad_alloc const&){return QUANTAPDF_ERROR_NOMEM;}
    catch(std::length_error const&){return QUANTAPDF_ERROR_UNSUPPORTED;}
    catch(...){return QUANTAPDF_ERROR_FORMAT;}
}
class source_outline_reader final : public source_text_outlines {
    projection p;
    reader tokens;
    static std::vector<graphics> saved_graphics(const std::vector<source_text_seed>& saved)
    {std::vector<graphics> result;for(auto const& g:saved) {QP_TEXT_STACK_GROW(result);result.push_back(outline_graphics(g));}return result;}
public:
    source_outline_reader(Obj resources,double left,double bottom,double height,bool swap_axes,source_text_seed seed,
                          const std::vector<source_text_seed>& saved,
                          source_mixed_callbacks callbacks) :
        p(resources,callbacks.redaction?&callbacks.redaction->geometry:nullptr),
        tokens(p,resources,outline_graphics(seed),0u,saved_graphics(saved))
    {p.outline_mode=true;p.outline_left=left;p.outline_bottom=bottom;p.outline_height=height;p.outline_swap_axes=swap_axes;p.source_mixed=callbacks;}
    quantapdf_status consume(Obj object) override {return outline_result([&]{tokens.handleObject(object);});}
    quantapdf_status draw_form(Obj form) override {return outline_result([&]{tokens.draw_form(form);});}
    quantapdf_status finish() override {return outline_result([&]{tokens.handleEOF();});}
    const std::vector<source_outline_paint>& paints() const override {return p.outline_paints;}
};
}
quantapdf_status make_source_text_outlines(
    QPDFObjectHandle resources,double left,double bottom,double height,bool swap_axes,source_text_seed seed,
    const std::vector<source_text_seed>& saved,
    source_mixed_callbacks callbacks,std::unique_ptr<source_text_outlines>& out)
{
    return outline_result([&]{out=std::make_unique<source_outline_reader>(resources,left,bottom,height,swap_axes,seed,saved,callbacks);});
}
}

extern "C" quantapdf_status quantapdf_qpdf_extract_text(quantapdf_qpdf_document *document,int page_index,char **out_utf8,size_t *out_size)
{
    if(out_utf8) *out_utf8=nullptr;
    if(out_size) *out_size=0;
    if(!document || page_index<0 || !out_utf8 || !out_size) return QUANTAPDF_ERROR_ARGUMENT;
    try {
        quantapdf_qpdf_page_geometry geometry={}; auto status=quantapdf_qpdf_load_page_geometry(*document->pdf,page_index,&geometry); if(status!=QUANTAPDF_OK) return status;
        Obj resources=quantapdf_qpdf_inherited_value(geometry.page,"/Resources"); need(resources.isNull() || resources.isDictionary());
        projection p(resources); p.content(geometry.page.getKey("/Contents"),resources,graphics{},0u);
        char *copy=static_cast<char *>(std::malloc(p.output.size()+1u)); need(copy!=nullptr,QUANTAPDF_ERROR_NOMEM);
        std::memcpy(copy,p.output.c_str(),p.output.size()+1u); *out_utf8=copy; *out_size=p.output.size(); return QUANTAPDF_OK;
    } catch(failure const& e) { return e.status; }
      catch(std::bad_alloc const&) { return QUANTAPDF_ERROR_NOMEM; }
      catch(std::length_error const&) { return QUANTAPDF_ERROR_UNSUPPORTED; }
      catch(QPDFExc const&) { return QUANTAPDF_ERROR_FORMAT; }
      catch(std::runtime_error const&) { return QUANTAPDF_ERROR_FORMAT; }
      catch(...) { return QUANTAPDF_ERROR_BACKEND; }
}

extern "C" quantapdf_status quantapdf_qpdf_detect_paragraphs(
    quantapdf_qpdf_edit* edit,int page_index,quantapdf_pdf_paragraph_frame** frames,
    size_t* count,char** text)
{
    try {
        QPDF* pdf=nullptr;
        auto status=quantapdf_qpdf_borrow_edit(edit,&pdf);
        if(status!=QUANTAPDF_OK)return status;
        quantapdf_qpdf_page_geometry geometry{};
        status=quantapdf_qpdf_load_page_geometry(*pdf,page_index,&geometry);
        if(status!=QUANTAPDF_OK)return status;
        auto resources=quantapdf_qpdf_inherited_value(geometry.page,"/Resources");
        if(resources.isNull())resources=Obj::newDictionary();
        need(resources.isDictionary());
        auto index=quantapdf_qpdf_make_paint_index(resources);
        projection p(resources,&geometry);
        p.detection=index.get();
        p.content(geometry.page.getKey("/Contents"),resources,graphics{},0u);
        index->finish();
        detect_paragraphs(p,frames,count,text);
        return QUANTAPDF_OK;
    } catch(failure const& e) { return e.status; }
      catch(std::bad_alloc const&) { return QUANTAPDF_ERROR_NOMEM; }
      catch(std::length_error const&) { return QUANTAPDF_ERROR_UNSUPPORTED; }
      catch(QPDFExc const& e) { return quantapdf_status_from_qpdf(e); }
      catch(std::runtime_error const&) { return QUANTAPDF_ERROR_FORMAT; }
      catch(...) { return QUANTAPDF_ERROR_BACKEND; }
}

extern "C" quantapdf_status quantapdf_qpdf_extract_structured_text(
    quantapdf_qpdf_document *document,int page_index,quantapdf_text_page **out_text)
{
    if(!out_text) return QUANTAPDF_ERROR_ARGUMENT;
    *out_text=nullptr;
    if(!document || page_index<0) return QUANTAPDF_ERROR_ARGUMENT;
    try {
        quantapdf_qpdf_page_geometry geometry={};
        auto status=quantapdf_qpdf_load_page_geometry(*document->pdf,page_index,&geometry);
        if(status!=QUANTAPDF_OK) return status;
        Obj resources=quantapdf_qpdf_inherited_value(geometry.page,"/Resources");
        need(resources.isNull() || resources.isDictionary());
        projection p(resources,&geometry); p.content(geometry.page.getKey("/Contents"),resources,graphics{},0u);
        *out_text=publish(p); return QUANTAPDF_OK;
    } catch(failure const& e) { return e.status; }
      catch(std::bad_alloc const&) { return QUANTAPDF_ERROR_NOMEM; }
      catch(std::length_error const&) { return QUANTAPDF_ERROR_UNSUPPORTED; }
      catch(QPDFExc const&) { return QUANTAPDF_ERROR_FORMAT; }
      catch(std::runtime_error const&) { return QUANTAPDF_ERROR_FORMAT; }
      catch(...) { return QUANTAPDF_ERROR_BACKEND; }
}

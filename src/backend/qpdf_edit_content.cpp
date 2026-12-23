#include "qpdf_document_internal.h"
#include "document_backend.h"
#include "qpdf_composer.h"
#include "qpdf_image_stream.h"
#include "qpdf_page_ir.h"
#include "qpdf_reflow.h"
#include "ir/ir.h"

#include <qpdf/QPDFMatrix.hh>
#include <qpdf/QPDFPageObjectHelper.hh>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using Obj=QPDFObjectHandle;
using Request=quantapdf_backend_content_request;
using Failure=quantapdf::detail::image_stream_error;
constexpr size_t max_bytes=quantapdf_edit_max_bytes;
constexpr size_t max_tokens=1000000u;

void require(bool ok,quantapdf_status status=QUANTAPDF_ERROR_FORMAT)
{
    if(!ok)throw Failure{status};
}

std::string contents(Obj page)
{
    std::string bytes;
    auto append=[&](Obj part) {
        require(bytes.size()<max_bytes,QUANTAPDF_ERROR_UNSUPPORTED);
        if(!bytes.empty())bytes+='\n';
        auto data=quantapdf::detail::qpdf_read_stream(part,max_bytes-bytes.size(),qpdf_dl_specialized);
        bytes.append(data.begin(),data.end());
    };
    Obj streams=page.getKey("/Contents");
    if(streams.isArray()) {
        const int count=streams.getArrayNItems();
        require(count<=quantapdf_edit_max_streams,QUANTAPDF_ERROR_UNSUPPORTED);
        for(int i=0;i<count;++i)append(streams.getArrayItem(i));
    } else if(!streams.isNull())append(streams);
    return bytes;
}

struct Graphics {
    QPDFMatrix ctm;
    int mode=0;
};

struct Occurrence {
    size_t start=0,end=0;
    quantapdf_page_object_kind kind{};
    Graphics state;
    Obj form=Obj::newNull();
    std::string retained,binding;
};

struct Level;
// Indices identify invocations, even when several Do operators share a
// stream. Each distinct prefix needs only one parse and one detached copy.
struct Selection {
    std::map<size_t,Selection> children;
    std::map<std::string,size_t> references;
    size_t frame=SIZE_MAX;
    Occurrence target;
    std::unique_ptr<Level> scope;
};

// qpdf owns tokenization, including arrays, escaped strings and inline
// image data. Keep source offsets only for the requested occurrence.
class Reader final : public Obj::ParserCallbacks {
    const Request request;
    const std::string_view bytes;
    Obj resources;
    Graphics state;
    Selection* selection;
    std::vector<Graphics> stack;
    std::vector<Obj> args;
    std::optional<quantapdf::detail::inline_image_reader> image;
    size_t tokens=0,first=0,begin=0,tail=0,depth=0,marked=0;
    size_t isolated=SIZE_MAX;
    Occurrence* enclosed=nullptr;
    bool text=false,shown=false,path=false,clip=false,protected_paint=false;
    bool selected() const
    {
        if(selection)return selection->children.contains(count);
        return request.action!=QUANTAPDF_CONTENT_LIST && request.index==count;
    }
    void arity(size_t n) const {require(args.size()==n);}
    double number(size_t i) const
    {
        require(args[i].isNumber());
        double v=args[i].getNumericValue();
        require(std::isfinite(v));
        return v;
    }
    void record(quantapdf_page_object_kind kind,size_t start,size_t end)
    {
        if(selected()) {
            require(!protected_paint && !marked,QUANTAPDF_ERROR_UNSUPPORTED);
            target.start=start;
            target.end=end;
            target.kind=kind;
            target.state=state;
            if(selection) {
                selection->children.at(count).target=std::move(target);
                target=Occurrence{};
            }
        }
        if(count<request.capacity)kinds.push_back(kind);
        ++count;
    }
    void show(const std::string& op,size_t end)
    {
        require(text);
        arity(op=="\""?3u:1u);
        require(op=="TJ"?args[0].isArray():args.back().isString());
        shown=true;
        protected_paint|=state.mode>=4 || marked!=0;
        if(!selected() || request.action==QUANTAPDF_CONTENT_MOVE ||
           request.action==QUANTAPDF_CONTENT_DESCEND)return;
        // Text-state and color changes survive ET. Remove only text shows,
        // retaining the two persistent spacing assignments of double quote.
        require(first>=tail);
        target.retained.append(bytes,tail,first-tail);
        if(op=="\"") {
            require(args[0].isNumber() && args[1].isNumber());
            target.retained+=" "+args[0].unparse()+" Tw "+args[1].unparse()+" Tc ";
        } else target.retained+=' ';
        tail=end;
    }
    void operation(const std::string& op,size_t end)
    {
        if(selection) {
            // When q [cm ...] BT ... ET Q is a complete isolated block,
            // no state survives. Replacing the whole block avoids nesting
            // another save/restore pair on every subsequent reflow.
            if(enclosed) {
                if(op=="Q" && !stack.empty()) {
                    enclosed->start=isolated;
                    enclosed->end=end;
                    enclosed->state=stack.back();
                    enclosed->retained.clear();
                }
                enclosed=nullptr;
                isolated=SIZE_MAX;
            }
            if(!text) {
                if(op=="q")isolated=first;
                else if(op!="cm" && op!="BT")isolated=SIZE_MAX;
            }
            if((op=="Tf" || op=="Do") && !args.empty() && args[0].isName()) {
                auto name=args[0].getName();
                if(name.starts_with("/QPFlow")) {
                    ++selection->references[name];
                    if(selected() && (text || op=="Do"))target.binding=name;
                }
            }
        }
        const bool construct=op=="m" || op=="l" || op=="h" || op=="c" || op=="v" || op=="y" || op=="re";
        const bool paint=op=="f" || op=="F" || op=="f*" || op=="S" || op=="s" ||
                         op=="B" || op=="B*" || op=="b" || op=="b*";
        if(construct) {
            require(!text && !clip);
            if(!path) {
                require(op=="m" || op=="re");
                begin=first;
                path=true;
            }
            arity(op=="h"?0u:op=="c"?6u:op=="m" || op=="l"?2u:4u);
            for(size_t i=0;i<args.size();++i)number(i);
        } else if(op=="W" || op=="W*") {
            arity(0);require(!text);clip=true;
        } else if(paint || op=="n") {
            arity(0);require(!text);
            if(paint && path) {
                protected_paint|=clip;
                record(QUANTAPDF_PAGE_OBJECT_PATH,begin,end);
            }
            path=clip=protected_paint=false;
        } else if(op=="BT") {
            arity(0);require(!text && !path && !clip);
            text=true;shown=false;begin=tail=first;depth=stack.size();
            protected_paint=marked!=0;
        } else if(op=="ET") {
            arity(0);require(text && stack.size()==depth);
            if(shown) {
                if(selected() && (request.action==QUANTAPDF_CONTENT_DELETE ||
                                  request.action==QUANTAPDF_CONTENT_REFLOW ||
                                  request.action==QUANTAPDF_CONTENT_REPLACE))
                    target.retained.append(bytes,tail,end-tail);
                record(QUANTAPDF_PAGE_OBJECT_TEXT,begin,end);
                if(selection && isolated!=SIZE_MAX && selection->children.contains(count-1u))
                    enclosed=&selection->children.at(count-1u).target;
            } else if(selection)target.binding.clear();
            if(!enclosed)isolated=SIZE_MAX;
            text=protected_paint=false;
        } else if(op=="Tj" || op=="TJ" || op=="'" || op=="\"") {
            show(op,end);
        } else if(op=="Do") {
            arity(1);require(!text && !path && !clip && args[0].isName());
            Obj objects=resources.getKey("/XObject");require(objects.isDictionary());
            Obj ref=objects.getKey(args[0].getName());require(ref.isStream());
            Obj type=ref.getDict().getKey("/Subtype");
            const bool form=type.isNameAndEquals("/Form");
            require(form || type.isNameAndEquals("/Image"),QUANTAPDF_ERROR_UNSUPPORTED);
            if(selected() && form)target.form=ref;
            record(form?QUANTAPDF_PAGE_OBJECT_FORM:QUANTAPDF_PAGE_OBJECT_IMAGE,first,end);
        } else if(op=="BI") {
            arity(0);require(!text && !path && !clip);
            begin=first;image.emplace();
        } else {
            // Interleaved state changes in a path must not disappear with
            // its geometry. Only contiguous, unclipped paths are editable.
            if(path)protected_paint=true;
            if(op=="q") {
                arity(0);stack.push_back(state);
            } else if(op=="Q") {
                arity(0);require(!stack.empty() && (!text || stack.size()>depth));
                state=stack.back();stack.pop_back();
            } else if(op=="cm") {
                arity(6);require(!text,QUANTAPDF_ERROR_UNSUPPORTED);
                state.ctm.concat(QPDFMatrix(number(0),number(1),number(2),number(3),number(4),number(5)));
            } else if(op=="Tr") {
                arity(1);const double mode=number(0);
                require(mode>=0 && mode<=7 && mode==std::floor(mode));
                state.mode=static_cast<int>(mode);
            } else if(op=="BMC" || op=="BDC") {
                ++marked;
            } else if(op=="EMC") {
                require(marked>0);--marked;
            } else if(op=="sh" || op=="ID" || op=="EI") {
                throw Failure{QUANTAPDF_ERROR_UNSUPPORTED};
            }
        }
    }
public:
    size_t count=0;
    std::vector<quantapdf_page_object_kind> kinds;
    Occurrence target;
    Reader(const Request& r,std::string_view data,Obj resources,Graphics initial={},
           Selection* selected_nodes=nullptr):
        request(r),bytes(data),resources(resources),state(initial),selection(selected_nodes) {}
    void handleObject(Obj token,size_t offset,size_t length) override
    {
        require(++tokens<=max_tokens,QUANTAPDF_ERROR_UNSUPPORTED);
        require(offset<=bytes.size() && length<=bytes.size()-offset);
        if(image) {
            if(image->consume(token)) {
                record(QUANTAPDF_PAGE_OBJECT_IMAGE,begin,offset+length);
                image.reset();
            }
            return;
        }
        require(!token.isInlineImage());
        if(args.empty())first=offset;
        if(!token.isOperator()) {
            require(args.size()<64u,QUANTAPDF_ERROR_UNSUPPORTED);
            args.push_back(token);return;
        }
        operation(token.getOperatorValue(),offset+length);
        args.clear();
    }
    void handleEOF() override
    {
        require(!text && !path && !clip && !image && !marked && stack.empty() && args.empty());
    }
};

class PaintIndex final : public quantapdf_qpdf_paint_index {
    std::vector<std::unique_ptr<Reader>> stack;
    size_t parent=SIZE_MAX;
    void push(Obj resources)
    {
        Request list{};
        list.action=QUANTAPDF_CONTENT_LIST;
        stack.push_back(std::make_unique<Reader>(list,std::string_view{},resources));
    }
public:
    explicit PaintIndex(Obj resources) {push(resources);}
    void observe(Obj token,size_t paints) override
    {
        // Child paints have already been attributed when their Do returns.
        auto& reader=*stack.back();
        owners.resize(paints,{reader.count,parent});
        reader.handleObject(token,0,0);
    }
    void enter(Obj resources) override
    {
        parents.push_back({stack.back()->count,parent});
        parent=parents.size()-1u;
        push(resources);
    }
    void leave() override
    {
        stack.back()->handleEOF();
        stack.pop_back();
        parent=parents[parent].parent;
    }
    void finish() override
    {
        require(stack.size()==1u);
        stack.back()->handleEOF();
        stack.clear();
    }
};

// Map displayed, downward-positive points into the PDF user space in
// effect at this occurrence, including the page's own rotation and unit.
QPDFMatrix local_space(const quantapdf_qpdf_page_geometry& page,const QPDFMatrix& m)
{
    const double det=m.a*m.d-m.b*m.c;
    require(std::isfinite(det) && det!=0,QUANTAPDF_ERROR_UNSUPPORTED);
    QPDFMatrix inverse(m.d/det,-m.b/det,-m.c/det,m.a/det,
        (m.c*m.f-m.d*m.e)/det,(m.b*m.e-m.a*m.f)/det);
    const double u=1.0/page.user_unit;
    switch(page.rotation) {
    case 0: inverse.concat(QPDFMatrix(u,0,0,-u,page.left,page.top));break;
    case 90: inverse.concat(QPDFMatrix(0,u,u,0,page.left,page.bottom));break;
    case 180: inverse.concat(QPDFMatrix(-u,0,0,u,page.right,page.bottom));break;
    case 270: inverse.concat(QPDFMatrix(0,-u,-u,0,page.right,page.top));break;
    }
    return inverse;
}

std::string cm(QPDFMatrix const& m)
{
    std::string result;
    for(double n:{m.a,m.b,m.c,m.d,m.e,m.f}) {
        require(std::isfinite(n) && std::abs(n)<=1000000.0,QUANTAPDF_ERROR_UNSUPPORTED);
        result+=Obj::newReal(n,9).unparse()+" ";
    }
    return result+"cm\n";
}

Obj compose_form(QPDF& destination,const quantapdf_ir& source)
{
    // This view borrows the Composer. Suppress only its page background.
    auto page=source.pages[0];
    page.suppress_background=1;
    auto view=source;
    view.pages=&page;
    unsigned char *data=nullptr;
    size_t size=0;
    auto status=quantapdf_qpdf_compose(&view,&data,&size);
    require(status==QUANTAPDF_OK,status);
    std::unique_ptr<unsigned char,decltype(&std::free)> owner(data,std::free);
    QPDF foreign;
    foreign.processMemoryFile("replacement",reinterpret_cast<const char*>(data),size);
    foreign.setImmediateCopyFrom(true);
    auto form=QPDFPageObjectHelper(foreign.getAllPages().at(0)).getFormXObjectForPage(false);
    return destination.copyForeignObject(form);
}

struct Level {
    Obj resources;
    std::string bytes;
    Occurrence target;
    bool added_resource=false;

    std::string bind(Obj ref,const char* category="/XObject",const char* prefix="/QPContent")
    {
        auto copy=resources.unsafeShallowCopy();
        auto objects=copy.getKey(category);
        require(objects.isNull() || objects.isDictionary());
        objects=objects.isNull()?Obj::newDictionary():objects.unsafeShallowCopy();
        int suffix=0;
        const auto name=copy.getUniqueResourceName(prefix,suffix);
        objects.replaceKey(name,ref);
        copy.replaceKey(category,objects);
        resources=copy;
        added_resource=true;
        return name;
    }
    Obj clone(Obj original) const
    {
        auto copy=original.copyStream();
        copy.replaceStreamData(bytes,Obj::newNull(),Obj::newNull());
        if(added_resource)copy.getDict().replaceKey("/Resources",resources);
        return copy;
    }
    void splice(const std::string& change)
    {
        const size_t length=target.end-target.start;
        require(change.size()<=max_bytes-(bytes.size()-length),QUANTAPDF_ERROR_UNSUPPORTED);
        bytes.replace(target.start,length,change);
    }
};

void publish(QPDF& pdf,quantapdf_qpdf_page_geometry& page,const Level& root)
{
    auto next=page.page.unsafeShallowCopy();
    if(root.added_resource)next.replaceKey("/Resources",root.resources);
    next.replaceKey("/Contents",pdf.newStream(root.bytes));
    // Publish both the detached resources and contents with one page swap.
    pdf.replaceObject(page.page.getObjGen(),next);
}

void apply(QPDF& pdf,quantapdf_qpdf_page_geometry& page,
           const Request& request,std::vector<Level>& levels)
{
    auto& leaf=levels.back();
    const auto& target=leaf.target;
    std::string change="\n";
    if(request.action==QUANTAPDF_CONTENT_MOVE) {
        auto local=local_space(page,target.state.ctm);
        const auto p=request.point;
        const double x=local.a*p.x+local.c*p.y,y=local.b*p.x+local.d*p.y;
        // An inverse translation preserves persistent text/graphics state
        // that a surrounding q/Q pair would incorrectly discard.
        change+=cm(QPDFMatrix(1,0,0,1,x,y));
        change.append(leaf.bytes,target.start,target.end-target.start);
        change+="\n"+cm(QPDFMatrix(1,0,0,1,-x,-y));
    } else {
        if(request.action==QUANTAPDF_CONTENT_REPLACE) {
            auto local=local_space(page,target.state.ctm);
            local.translate(request.point.x,request.point.y+request.replacement->pages[0].height_points);
            local.scale(1,-1);
            change+="q\n"+cm(local);
            const auto name=leaf.bind(compose_form(pdf,*request.replacement));
            change+="BT 0 Tc 0 Tw 100 Tz 0 Ts 0 Tr ET\n"+name+" Do\nQ\n";
        }
        change+=target.retained+"\n";
    }
    leaf.splice(change);
    // Clone just the selected chain, replacing each individual Do. Other
    // callers of the same resource keep the original stream and dictionary.
    size_t remaining=max_bytes;
    for(size_t i=levels.size()-1u;i>0u;--i) {
        auto& child=levels[i];
        auto& parent=levels[i-1u];
        require(child.bytes.size()<=remaining,QUANTAPDF_ERROR_UNSUPPORTED);
        remaining-=child.bytes.size();
        parent.splice("\n"+parent.bind(child.clone(parent.target.form))+" Do\n");
    }
    const auto& root=levels.front();
    require(root.bytes.size()<=remaining,QUANTAPDF_ERROR_UNSUPPORTED);
    publish(pdf,page,root);
}

Level descend(Obj form,const Obj& page_resources,Graphics& state,size_t& remaining)
{
    const auto dict=form.getDict();
    // Duplicating structural IDs would corrupt the tagged PDF parent tree.
    for(auto key:{"/Group","/OC","/Ref","/OPI","/StructParent","/StructParents"})
        require(dict.getKey(key).isNull(),QUANTAPDF_ERROR_UNSUPPORTED);
    auto type=dict.getKey("/FormType");
    require(type.isNull() || (type.isInteger() && type.getIntValue()==1),QUANTAPDF_ERROR_UNSUPPORTED);
    require(dict.getKey("/BBox").isRectangle());
    auto matrix=dict.getKey("/Matrix");
    if(!matrix.isNull()) {
        require(matrix.isMatrix());
        state.ctm.concat(QPDFMatrix(matrix.getArrayAsMatrix()));
    }
    auto scope=dict.getKey("/Resources");
    // A legacy Form with no Resources uses the effective page resources,
    // even when its immediate parent has a private resource dictionary.
    if(scope.isNull())scope=page_resources;
    require(scope.isDictionary());
    auto data=quantapdf::detail::qpdf_read_stream(form,remaining,qpdf_dl_specialized);
    remaining-=data.size();
    return {scope,std::string(data.begin(),data.end()),{}};
}

struct FlowPage {
    quantapdf_qpdf_page_geometry page{};
    Level root;
    Selection plan;
};

void resolve_page(FlowPage& entry,const quantapdf_pdf_flow_page& group,
                  size_t offset,const Request& request,QPDF& parser,size_t& remaining)
{
    auto& [page,root,plan]=entry;
    for(size_t i=0;i<group.frame_count;++i) {
        const auto& frame=group.frames[i];
        const auto& path=frame.path;
        const auto& b=frame.bounds;
        require(path.depth && path.depth<=QUANTAPDF_PAGE_OBJECT_PATH_CAPACITY &&
                b.x0>=0 && b.y0>=0 && b.x0<b.x1 && b.y0<b.y1 &&
                b.x1<=page.public_width && b.y1<=page.public_height,QUANTAPDF_ERROR_ARGUMENT);
        auto* node=&plan;
        for(size_t j=0;j<path.depth;++j) {
            require(node->frame==SIZE_MAX,QUANTAPDF_ERROR_ARGUMENT);
            node=&node->children[path.indices[j]];
        }
        require(node->frame==SIZE_MAX && node->children.empty(),QUANTAPDF_ERROR_ARGUMENT);
        node->frame=offset+i;
    }

    // Resolve all targets before creating any PDF objects. A bad last
    // frame cannot leave a partially edited page or a new font behind.
    root.bytes=contents(page.page);
    require(root.bytes.size()<=remaining,QUANTAPDF_ERROR_UNSUPPORTED);
    remaining-=root.bytes.size();
    root.resources=quantapdf_qpdf_inherited_value(page.page,"/Resources");
    if(root.resources.isNull())root.resources=Obj::newDictionary();
    require(root.resources.isDictionary());
    std::set<QPDFObjGen> ancestors;
    auto resolve=[&](auto&& self,Selection& node,Level& level,Graphics state)->void {
        Reader reader(request,level.bytes,level.resources,state,&node);
        parser.newStream(level.bytes).parseAsContents(&reader);
        require(!parser.anyWarnings());
        require(node.children.rbegin()->first<reader.count,QUANTAPDF_ERROR_ARGUMENT);
        for(auto& [index,child]:node.children) {
            auto& target=child.target;
            if(child.frame!=SIZE_MAX) {
                require(target.kind==QUANTAPDF_PAGE_OBJECT_TEXT,QUANTAPDF_ERROR_ARGUMENT);
                continue;
            }
            require(target.form.isStream(),QUANTAPDF_ERROR_ARGUMENT);
            auto id=target.form.getObjGen();
            require(ancestors.insert(id).second);
            auto initial=target.state;
            child.scope=std::make_unique<Level>(descend(target.form,root.resources,initial,remaining));
            self(self,child,*child.scope,initial);
            ancestors.erase(id);
        }
    };
    resolve(resolve,plan,root,Graphics{});
}

void write_page(FlowPage& entry,const quantapdf_reflow_content& content,size_t& remaining)
{
    auto& [page,root,plan]=entry;
    auto write=[&](auto&& self,Selection& node,Level& level)->void {
        size_t cursor=0;
        std::string revised,name;
        // Visit in paint order while taking text in the caller's frame order.
        for(auto& [index,child]:node.children) {
            const auto& target=child.target;
            revised.append(level.bytes,cursor,target.start-cursor);
            if(child.scope) {
                self(self,child,*child.scope);
                auto copy=child.scope->clone(target.form);
                revised+=level.bind(copy,"/XObject","/QPFlowForm")+" Do";
            } else {
                if(name.empty())name=level.bind(content.font,"/Font","/QPFlow");
                auto local=local_space(page,target.state.ctm);
                local.scale(1,-1);
                revised+="q\n"+cm(local)+"BT 0 Tc 0 Tw 100 Tz 0 Ts 0 Tr "+name+
                    content.style+content.shows[child.frame]+"ET\nQ";
                if(!target.retained.empty())revised+="\n"+target.retained;
            }
            // Only discard locally created bindings whose last direct use
            // was removed. Parsed resources can have legacy implicit users.
            if(target.retained.empty() && !target.binding.empty() &&
               --node.references.at(target.binding)==0) {
                auto dict=level.resources.getKey(child.scope?"/XObject":"/Font");
                auto ref=dict.getKey(target.binding);
                // copyStream may preserve the offset of the source stream.
                // Its detached dictionary belongs to this edit.
                if(ref.isIndirect() && (ref.isStream()?ref.getDict():ref).getParsedOffset()<0)
                    dict.removeKey(target.binding);
            }
            cursor=target.end;
        }
        revised.append(level.bytes,cursor);
        require(revised.size()<=remaining,QUANTAPDF_ERROR_UNSUPPORTED);
        remaining-=revised.size();
        level.bytes=std::move(revised);
    };
    write(write,plan,root);
}

void reflow(quantapdf_qpdf_edit& edit,QPDF& pdf,const Request& request)
{
    const auto& paragraph=*request.paragraph;
    constexpr size_t tokens_per_line=9u;
    require(paragraph.page_count<=quantapdf_edit_max_streams &&
            std::strlen(paragraph.text)<=max_tokens/tokens_per_line,QUANTAPDF_ERROR_UNSUPPORTED);
    std::vector<FlowPage> pages(paragraph.page_count);
    std::set<QPDFObjGen> seen;
    std::vector<quantapdf_pdf_text_frame> frames;
    size_t remaining=max_bytes;
    QPDF parser;
    parser.emptyPDF();
    parser.setSuppressWarnings(true);
    for(size_t i=0;i<pages.size();++i) {
        const auto& group=paragraph.pages[i];
        require(group.page_index>=0 && group.frames && group.frame_count,QUANTAPDF_ERROR_ARGUMENT);
        require(group.frame_count<=quantapdf_edit_max_streams-frames.size(),QUANTAPDF_ERROR_UNSUPPORTED);
        auto& entry=pages[i];
        auto status=quantapdf_qpdf_load_page_geometry(pdf,group.page_index,&entry.page);
        require(status==QUANTAPDF_OK,status);
        require(seen.insert(entry.page.page.getObjGen()).second,QUANTAPDF_ERROR_ARGUMENT);
        resolve_page(entry,group,frames.size(),request,parser,remaining);
        frames.insert(frames.end(),group.frames,group.frames+group.frame_count);
    }
    quantapdf_reflow_content content;
    auto status=quantapdf_qpdf_layout_paragraph(pdf,paragraph,frames,content);
    require(status==QUANTAPDF_OK,status);
    remaining=max_bytes;
    std::vector<quantapdf_qpdf_page_change> updates;
    for(auto& entry:pages) {
        write_page(entry,content,remaining);
        updates.push_back({entry.page.page,entry.root.resources,pdf.newStream(entry.root.bytes)});
    }
    quantapdf_qpdf_publish_pages(edit,updates);
}
}

std::unique_ptr<quantapdf_qpdf_paint_index> quantapdf_qpdf_make_paint_index(Obj resources)
{
    return std::make_unique<PaintIndex>(resources);
}

extern "C" void quantapdf_qpdf_paint_path(const quantapdf_qpdf_paint_index *index,
    size_t operation,quantapdf_page_object_path *out_path)
{
    // The source reader bounds Form nesting before entering each child.
    auto current=index->owners[operation];
    out_path->depth=0;
    for(;;) {
        out_path->indices[out_path->depth++]=current.index;
        if(current.parent==SIZE_MAX)break;
        current=index->parents[current.parent];
    }
    std::reverse(out_path->indices,out_path->indices+out_path->depth);
}

extern "C" void quantapdf_qpdf_drop_paint_index(quantapdf_qpdf_paint_index *index)
{
    delete index;
}

quantapdf_status quantapdf_qpdf_page_content(
    quantapdf_qpdf_edit& edit,QPDF& pdf,int index,const Request& request) noexcept
{
    try {
        if(request.action==QUANTAPDF_CONTENT_REFLOW) {
            reflow(edit,pdf,request);
            return QUANTAPDF_OK;
        }
        quantapdf_qpdf_page_geometry page{};
        auto status=quantapdf_qpdf_load_page_geometry(pdf,index,&page);
        if(status!=QUANTAPDF_OK)return status;
        auto bytes=contents(page.page);
        Obj resources=quantapdf_qpdf_inherited_value(page.page,"/Resources");
        if(resources.isNull())resources=Obj::newDictionary();
        require(resources.isDictionary());
        std::vector<Level> levels;
        levels.reserve(request.parent_count+1u);
        levels.push_back({resources,std::move(bytes),{}});
        size_t remaining=max_bytes-levels.front().bytes.size();
        std::set<QPDFObjGen> ancestors;
        Graphics state;
        QPDF parser;
        parser.emptyPDF();
        parser.setSuppressWarnings(true);
        for(size_t i=0;i<=request.parent_count;++i) {
            auto& level=levels.back();
            Request step=request;
            if(i<request.parent_count) {
                step.action=QUANTAPDF_CONTENT_DESCEND;
                step.index=request.parents[i];
                step.capacity=0;
            }
            Reader reader(step,level.bytes,level.resources,state);
            parser.newStream(level.bytes).parseAsContents(&reader);
            require(!parser.anyWarnings());
            if(step.action==QUANTAPDF_CONTENT_LIST) {
                if(!reader.kinds.empty())std::copy(reader.kinds.begin(),reader.kinds.end(),request.kinds);
                *request.count=reader.count;
                return QUANTAPDF_OK;
            }
            require(step.index<reader.count,QUANTAPDF_ERROR_ARGUMENT);
            level.target=std::move(reader.target);
            if(step.action==QUANTAPDF_CONTENT_DESCEND) {
                auto form=level.target.form;
                require(form.isStream(),QUANTAPDF_ERROR_ARGUMENT);
                require(ancestors.insert(form.getObjGen()).second);
                state=level.target.state;
                levels.push_back(descend(form,resources,state,remaining));
            }
        }
        apply(pdf,page,request,levels);
        return QUANTAPDF_OK;
    } catch(Failure const& e) {return e.status;}
      catch(QPDFExc const& e) {return quantapdf_status_from_qpdf(e);}
      catch(std::bad_alloc const&) {return QUANTAPDF_ERROR_NOMEM;}
      catch(std::length_error const&) {return QUANTAPDF_ERROR_UNSUPPORTED;}
      catch(...) {return QUANTAPDF_ERROR_BACKEND;}
}

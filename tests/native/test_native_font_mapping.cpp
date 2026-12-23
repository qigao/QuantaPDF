#include <quantapdf/quantapdf.h>
#include "native_cjk_fixture.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <tuple>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#define CHECK(e) do { if(!(e)) { \
    std::fprintf(stderr,"Native font mapping failed at %d: %s\n",__LINE__,#e); \
    return EXIT_FAILURE; \
} } while(0)
#define OK(e) CHECK((e)==QUANTAPDF_OK)

bool write_pdf(const std::string& filename,const std::string& content);

namespace {
using namespace native_cjk;

int with_page(const std::string& filename,const std::string& bytes,auto inspect)
{
    CHECK(write_pdf(filename,bytes));
    quantapdf_document *document=nullptr;
    quantapdf_page *page=nullptr;
    OK(quantapdf_open(filename.c_str(),nullptr,&document));
    CHECK(std::remove(filename.c_str())==0);
    OK(quantapdf_load_page(document,0,&page));
    quantapdf_close(document);
    const auto result=inspect(page);
    quantapdf_drop_page(page);
    return result;
}

// Independent row masks for the 16 pt grid font. A 2 pt Tw applies only
// to <20>. The 2-byte <0020> draws 中 and TJ shifts 国 right by 2 pt.
bool ink(int x,int y)
{
    const auto within=[](int v,int a,int b){return v>=a && v<b;};
    if(within(x,1,7) && within(y,2,14) && (x==1 || x==6 || within(y,7,9)))return true;
    if(within(x,21,23) && within(y,1,15))return true;
    if(within(x,15,29) && within(y,4,12) && (x<17 || x>=27 || y<6 || y>=10))return true;
    if(within(x,33,47) && within(y,1,15)) {
        if(x<35 || x>=45 || y<3 || y>=13)return true;
        if((y==11 || y==4) && within(x,36,44))return true;
        if((y==8 && within(x,37,43)) || (within(x,39,41) && within(y,5,11)))return true;
        if(x==42 && y==6)return true;
    }
    if(within(x,47,61) && within(y,7,9))return true;
    return (within(x,63,77) && within(y,12,14)) ||
           (within(x,70,72) && within(y,2,12)) || (within(x,67,70) && within(y,2,4));
}

int check_render(quantapdf_page *page)
{
    for(int scale:{1,2}) {
        const quantapdf_render_options options{float(72*scale),0,0,{},0};
        quantapdf_bitmap *raw=nullptr;
        const auto status=quantapdf_render_page_with_options(page,&options,&raw);
        if(status!=QUANTAPDF_OK)std::fprintf(stderr,"CMap render returned %d\n",int(status));
        OK(status);
        std::unique_ptr<quantapdf_bitmap,decltype(&quantapdf_drop_bitmap)> bitmap(raw,quantapdf_drop_bitmap);
        const unsigned char *pixels=nullptr;
        size_t size=0;
        OK(quantapdf_bitmap_data(raw,&pixels,&size));
        CHECK(size==size_t(96*16*scale*scale*3));
        for(int y=0;y<16*scale;++y)for(int x=0;x<96*scale;++x) {
            const int expected=ink(x/scale,15-y/scale)?0:255;
            for(int ch=0;ch<3;++ch)if(pixels[3*(96*scale*y+x)+ch]!=expected) {
                std::fprintf(stderr,"CMap pixel (%d,%d) scale %d expected %d\n",x,y,scale,expected);
                return EXIT_FAILURE;
            }
        }
    }
    return EXIT_SUCCESS;
}

int check_text(quantapdf_page *page,const std::string& expected,quantapdf_text_page **structured)
{
    char *utf8=nullptr;
    size_t size=0;
    OK(quantapdf_extract_text(page,&utf8,&size));
    const std::string plain(utf8,size);
    quantapdf_free(utf8);
    CHECK(plain==expected);
    OK(quantapdf_extract_structured_text(page,structured));
    const char *span=nullptr;
    OK(quantapdf_text_span_text(*structured,0,0,0,&span,&size));
    CHECK(std::string(span,size)==expected);
    return EXIT_SUCCESS;
}

int mixed(const std::string& filename,const std::string& bytes,const std::string& expected="H 中国一丁")
{
    quantapdf_text_page *text=nullptr;
    const int checked=with_page(filename,bytes,[&](quantapdf_page *page) {
        CHECK(check_render(page)==EXIT_SUCCESS);
        return check_text(page,expected,&text);
    });
    CHECK(checked==EXIT_SUCCESS);
    for(const auto& [word,left,right]:std::initializer_list<std::tuple<const char*,int,int>>{
        {"中",14,30},{"中国",14,48},{"一丁",46,78}}) {
        quantapdf_search_result hit{};
        hit.struct_size=sizeof(hit);
        size_t count=0;
        OK(quantapdf_text_search(text,word,&hit,1,&count));
        CHECK(count==1 && hit.quad.ul.x==left && hit.quad.ur.x==right &&
              hit.quad.ul.y==0 && hit.quad.ll.y==16);
    }
    quantapdf_drop_text_page(text);
    return EXIT_SUCCESS;
}

int reused_outlines(const std::string& filename)
{
    // Three codes select GID 3 with separate PDF widths, paints and scales.
    // GID 5 draws 一 in QuantaGrid and is an empty space in Roboto.
    const auto grid=original(encoding+"1 begincidchar <49> 8 endcidchar ",
        "BT /F 16 Tf 1 0 0 rg <49> Tj 0 0 1 rg <8140> Tj "
        "0 1 0 rg 200 Tz <0020> Tj 100 Tz 0 g <f08040> Tj /R 16 Tf <00050005> Tj ET");
    const auto roboto=native_ttf_fixture();
    auto pdf=QPDF::create(),other=QPDF::create();
    pdf->processMemoryFile("grid",grid.data(),grid.size());
    other->processMemoryFile("Roboto",roboto.data(),roboto.size());
    auto fonts=[](QPDF& doc) {
        auto page=doc.getAllPages().front();
        return page.getKey("/Resources").getKey("/Font");
    };
    fonts(*pdf).replaceKey("/R",pdf->copyForeignObject(fonts(*other).getKey("/F")));
    return with_page(filename,native_form_fixture::write(*pdf),[](quantapdf_page *page) {
        const quantapdf_render_options options{72,0,0,{},0};
        quantapdf_bitmap *raw=nullptr;
        OK(quantapdf_render_page_with_options(page,&options,&raw));
        std::unique_ptr<quantapdf_bitmap,decltype(&quantapdf_drop_bitmap)> bitmap(raw,quantapdf_drop_bitmap);
        const unsigned char *pixels=nullptr;
        size_t size=0;
        OK(quantapdf_bitmap_data(raw,&pixels,&size));
        CHECK(size==96u*16u*3u);
        for(int y=0;y<16;++y)for(int x=0;x<96;++x) {
            auto middle=[&](int u){return u>=0 && u<16 && ink(u+14,15-y);};
            const bool red=middle(x),blue=middle(x-24),green=x>=40 && middle((x-40)/2);
            const bool black=x>=73 && x<87 && y>=7 && y<9;
            const bool white=!(red || blue || green || black);
            const auto pixel=pixels+3*(96*y+x);
            CHECK(pixel[0]==(white||red?255:0) && pixel[1]==(white||green?255:0) &&
                  pixel[2]==(white||blue?255:0));
        }
        return EXIT_SUCCESS;
    });
}

int undefined_codes(const std::string& filename)
{
    // 11 has no CID. 12 has a CID beyond the explicit glyph map.
    // Both select 一 via notdefrange. 13 uses notdefchar, and 14 uses
    // CID 0. The first three have no Unicode mappings.
    const auto codes=encoding+"0 usefont 1 begincidchar <12> 42 endcidchar "
        "1 beginnotdefrange <11> <12> 11 endnotdefrange 1 beginnotdefchar <13> 11 endnotdefchar";
    const auto unicode=unicode_map+"1 beginbfchar <14> <d840dc00> endbfchar";
    const auto bytes=original(codes,"BT /F 16 Tf <1112131448> Tj ET",unicode);
    return with_page(filename,bytes,[](quantapdf_page *page) {
        quantapdf_text_page *text=nullptr;
        CHECK(check_text(page,"\ufffd\ufffd\ufffd\U00020000H",&text)==EXIT_SUCCESS);
        quantapdf_search_result hit{};
        hit.struct_size=sizeof(hit);
        size_t count=0;
        OK(quantapdf_text_search(text,"H",&hit,1,&count));
        CHECK(count==1 && hit.quad.ul.x==64 && hit.quad.ur.x==72);
        quantapdf_drop_text_page(text);
        const quantapdf_render_options options{72,0,0,{},0};
        quantapdf_bitmap *bitmap=nullptr;
        OK(quantapdf_render_page_with_options(page,&options,&bitmap));
        const unsigned char *pixels=nullptr;
        size_t size=0;
        OK(quantapdf_bitmap_data(bitmap,&pixels,&size));
        CHECK(size==96u*16u*3u);
        for(int y=0;y<16;++y)for(int x=0;x<96;++x) {
            const bool black=x<48 ? x%16>=1 && x%16<15 && y>=7 && y<9 :
                x<64 ? x>=50 && x<62 && y>=2 && y<14 : ink(x-64,15-y) && x<72;
            CHECK(pixels[3*(y*96+x)]==(black?0:255));
        }
        quantapdf_drop_bitmap(bitmap);
        return EXIT_SUCCESS;
    });
}

int simple_roboto(const std::string& filename,bool layers)
{
    const auto bytes=simple_ttf(layers?
        "BT /F 24 Tf -8 Tc 1 0 0 rg 1 0 0 1 18 20 Tm (eo) Tj "
        "0 Tc 0 0 1 rg 1 0 0 1 24 20 Tm <e9> Tj 0 g 1 0 0 1 28 20 Tm (H) Tj ET":
        "BT /F 24 Tf 12 20 Td (Hello) Tj ET",false,
        [](QPDF&,Obj font,Obj,std::string&) {
            font.replaceKey("/Encoding",Obj::parse("<< /BaseEncoding /WinAnsiEncoding >>"));
        },layers);
    return with_page(filename,bytes,[&](quantapdf_page *page) {
        if(!layers) {
            quantapdf_text_page *text=nullptr;
            CHECK(check_text(page,"Hello",&text)==EXIT_SUCCESS);
            quantapdf_drop_text_page(text);
        }
        for(int dpi:{72,96,144}) {
            const quantapdf_render_options options{float(dpi),0,0,{},0};
            quantapdf_bitmap *raw=nullptr;
            OK(quantapdf_render_page_with_options(page,&options,&raw));
            std::unique_ptr<quantapdf_bitmap,decltype(&quantapdf_drop_bitmap)> bitmap(raw,quantapdf_drop_bitmap);
            const unsigned char *pixels=nullptr;
            size_t size=0;
            OK(quantapdf_bitmap_data(raw,&pixels,&size));
            const auto path=std::filesystem::path(__FILE__).parent_path()/"goldens"/
                ((layers?"roboto-layers-":"roboto-hello-")+std::to_string(dpi)+"-m0.rgba");
            std::ifstream file(path,std::ios::binary);
            const std::vector<unsigned char> expected{std::istreambuf_iterator<char>(file),{}};
            CHECK(size!=0 && expected.size()*3u==size*4u);
            for(size_t i=0;i<size/3u;++i)CHECK(std::memcmp(pixels+i*3u,expected.data()+i*4u,3u)==0);
        }
        return EXIT_SUCCESS;
    });
}

int simple_grid(const std::string& filename)
{
    // H advances 12 pt here. Both spaces draw the same empty glyph but
    // advance by 4 + 2 and 8 respectively. Only code 32 gets Tw.
    const auto bytes=simple_ttf("BT /F 16 Tf 2 Tw <482048a048> Tj ET",true,
        [](QPDF& pdf,Obj font,Obj,std::string&) {
            font.replaceKey("/ToUnicode",cmap(pdf,"1 begincodespacerange <00> <ff> endcodespacerange "
                "3 beginbfchar <48> <4e2d> <20> <0020> <a0> <0020> endbfchar",true));
        });
    return with_page(filename,bytes,[](quantapdf_page *page) {
        quantapdf_text_page *text=nullptr;
        CHECK(check_text(page,"中 中 中",&text)==EXIT_SUCCESS);
        quantapdf_search_result hits[3]{};
        for(auto& hit:hits)hit.struct_size=sizeof(hit);
        size_t count=0;
        OK(quantapdf_text_search(text,"中",hits,3,&count));
        CHECK(count==3u && hits[0].quad.ur.x==12 && hits[1].quad.ul.x==18 &&
              hits[2].quad.ul.x==38 && hits[2].quad.ur.x==50);
        quantapdf_drop_text_page(text);
        const quantapdf_render_options options{72,0,0,{},0};
        quantapdf_bitmap *raw=nullptr;
        OK(quantapdf_render_page_with_options(page,&options,&raw));
        std::unique_ptr<quantapdf_bitmap,decltype(&quantapdf_drop_bitmap)> bitmap(raw,quantapdf_drop_bitmap);
        const unsigned char *pixels=nullptr;
        size_t size=0;
        OK(quantapdf_bitmap_data(raw,&pixels,&size));
        CHECK(size==128u*64u*3u);
        for(int y=0;y<64;++y)for(int x=0;x<128;++x) {
            auto h=[&](int u){return u>=0 && u<8 && ink(u,63-y);};
            const int expected=h(x)||h(x-18)||h(x-38)?0:255;
            for(int c=0;c<3;++c)CHECK(pixels[3*(128*y+x)+c]==expected);
        }
        return EXIT_SUCCESS;
    });
}

// Repackage QuantaGrid with independent symbol cmaps. Byte 48 selects 中,
// A0 selects H, and 20 is a space. These are not WinAnsi character codes.
void words(std::string& bytes,std::initializer_list<unsigned> values)
{
    for(auto value:values) {
        bytes.push_back(static_cast<char>(value>>8u));
        bytes.push_back(static_cast<char>(value));
    }
}

std::string symbol_segments(unsigned prefix)
{
    const unsigned space=prefix+32u,middle=prefix+72u,h=prefix+160u;
    std::string sub;
    // Direct deltas for 20 and 48. A0 uses glyphIdArray[0] plus a delta.
    words(sub,{4,50,0,8,8,2,0, space,middle,h,0xffff, 0, space,middle,h,0xffff,
               65536u+2u-space,65536u+3u-middle,1,1, 0,0,4,0, 3});
    return sub;
}

std::string symbol_trimmed(unsigned prefix)
{
    std::string sub;
    words(sub,{6,268,0,prefix+32u,129});
    for(unsigned i=32u;i<=160u;++i)words(sub,{i==32u?2u:i==72u?3u:i==160u?4u:0u});
    return sub;
}

std::string symbol_bytes()
{
    std::string sub;
    words(sub,{0,262,0});
    sub.resize(262u,'\0');
    sub[6+32]=2;sub[6+72]=3;sub[6+160]=4;
    return sub;
}

std::string symbol_font(const std::string& windows,const std::string& mac,
                        bool unicode,bool form,int flags=4)
{
    std::string table;
    if(windows.empty())words(table,{0,1, 1,0,0,12});
    else if(mac.empty())words(table,{0,1, 3,0,0,12});
    else words(table,{0,2, 1,0,0,20, 3,0,0,20u+static_cast<unsigned>(mac.size())});
    table+=mac;
    table+=windows;
    return simple_ttf("BT /F 16 Tf 2 Tw <48a02048> Tj ET",true,
        [&](QPDF& pdf,Obj font,Obj desc,std::string& program) {
            program=native_pdf_font_program(program,table);
            desc.replaceKey("/Flags",Obj::newInteger(flags));
            font.getKey("/Widths").setArrayItem(72-32,Obj::newInteger(1000));
            if(form)font.replaceKey("/Encoding",Obj::parse(
                "<< /BaseEncoding /WinAnsiEncoding /Differences [72 /space] >>"));
            else font.removeKey("/Encoding");
            if(unicode)font.replaceKey("/ToUnicode",cmap(pdf,
                "1 begincodespacerange <00> <ff> endcodespacerange "
                "3 beginbfchar <48> <4e2d> <a0> <0048> <20> <0020> endbfchar",true));
        },form);
}

std::string symbol_byte_limits()
{
    // Exercise the full (3,0) subrange. The first and last bytes have
    // explicit nonzero widths, and a NUL does not terminate the PDF string.
    return simple_ttf("BT /F 16 Tf 2 Tw <00ff2000> Tj ET",true,
        [](QPDF&,Obj font,Obj desc,std::string& program) {
            std::string table;
            words(table,{0,1, 3,0,0,12, 6,522,0,0xf200,256});
            auto widths=Obj::newArray();
            for(unsigned i=0;i<256u;++i) {
                words(table,{i==0?3u:i==32?2u:i==255?4u:0u});
                widths.appendItem(Obj::newInteger(i==0?1000:i==32?250:i==255?500:0));
            }
            program=native_pdf_font_program(program,table);
            desc.replaceKey("/Flags",Obj::newInteger(4));
            font.removeKey("/Encoding");
            font.replaceKey("/FirstChar",Obj::newInteger(0));
            font.replaceKey("/Widths",widths);
        });
}

int grid_run(const std::string& filename,const std::string& bytes,bool unicode=true)
{
    return with_page(filename,bytes,[&](quantapdf_page *page) {
        for(int scale:{1,2}) {
            const quantapdf_render_options options{float(72*scale),0,0,{},0};
            quantapdf_bitmap *raw=nullptr;
            OK(quantapdf_render_page_with_options(page,&options,&raw));
            std::unique_ptr<quantapdf_bitmap,decltype(&quantapdf_drop_bitmap)> bitmap(raw,quantapdf_drop_bitmap);
            const unsigned char *pixels=nullptr;
            size_t size=0;
            OK(quantapdf_bitmap_data(raw,&pixels,&size));
            CHECK(size==size_t(128*64*scale*scale*3));
            for(int y=0;y<64*scale;++y)for(int x=0;x<128*scale;++x) {
                const int u=x/scale,v=63-y/scale;
                const auto middle=[&](int x0){return x0>=0 && x0<16 && ink(x0+14,v);};
                const bool hit=middle(u) || (u>=16 && u<24 && ink(u-16,v)) || middle(u-30);
                for(int c=0;c<3;++c)CHECK(pixels[3*(128*scale*y+x)+c]==(hit?0:255));
            }
        }
        quantapdf_text_page *text=nullptr;
        if(!unicode) {
            char *utf8=nullptr;
            size_t size=1;
            CHECK(quantapdf_extract_text(page,&utf8,&size)==QUANTAPDF_ERROR_UNSUPPORTED && !utf8 && size==0);
            CHECK(quantapdf_extract_structured_text(page,&text)==QUANTAPDF_ERROR_UNSUPPORTED && !text);
            return EXIT_SUCCESS;
        }
        CHECK(check_text(page,"中H 中",&text)==EXIT_SUCCESS);
        quantapdf_search_result hits[2]{};
        for(auto& hit:hits)hit.struct_size=sizeof(hit);
        size_t count=0;
        OK(quantapdf_text_search(text,"中",hits,2,&count));
        CHECK(count==2 && hits[0].quad.ul.x==0 && hits[0].quad.ur.x==16 &&
              hits[1].quad.ul.x==30 && hits[1].quad.ur.x==46);
        quantapdf_drop_text_page(text);
        return EXIT_SUCCESS;
    });
}

int rejected(const std::string& filename,const std::string& bytes,quantapdf_status expected,bool unicode_only=false)
{
    return with_page(filename,bytes,[&](quantapdf_page *page) {
        if(unicode_only)CHECK(check_render(page)==EXIT_SUCCESS);
        else {
            quantapdf_bitmap *bitmap=reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
            CHECK(quantapdf_render_page(page,&bitmap)==expected && !bitmap);
        }
        char *text=reinterpret_cast<char*>(uintptr_t(1));
        size_t size=1;
        CHECK(quantapdf_extract_text(page,&text,&size)==expected && !text && size==0);
        quantapdf_text_page *structured=reinterpret_cast<quantapdf_text_page*>(uintptr_t(1));
        CHECK(quantapdf_extract_structured_text(page,&structured)==expected && !structured);
        return EXIT_SUCCESS;
    });
}

const std::string gb_show="BT /F 16 Tf 2 Tw [<4820d6d0> -125 <b9fa> 125 <d2bbb6a1>] TJ ET";
const std::string uni_show="BT /F 16 Tf 2 Tw [<00480020> -125 <4e2d> -125 <56fd> 125 <4e004e01>] TJ ET";
const std::string id_show="BT /F 16 Tf 2 Tw [<00290001> -125 <11cf> -125 <0753> 125 <104205e0>] TJ ET";

// Independent PDF widths and a sparse CIDToGIDMap for the same six
// QuantaGrid glyphs. No test data is read from the backend's tables.
std::string gb_pdf(const std::string& name,const std::string& content,bool form=false,
                   const std::string& unicode={},const std::string& parent={})
{
    return composite(content,form,[&](QPDF& pdf,Obj font) {
        auto face=font.getKey("/DescendantFonts").getArrayItem(0);
        auto info=Obj::parse("<< /Registry (Adobe) /Ordering (GB1) /Supplement 6 >>");
        face.replaceKey("/CIDSystemInfo",info);
        face.replaceKey("/DW",Obj::newInteger(1000));
        face.replaceKey("/W",Obj::parse("[1 [250] 41 [500] 853 [500] 7716 [250]]"));
        std::string glyphs(2*22355,'\0');
        for(const auto& [cid,gid]:std::initializer_list<std::pair<unsigned,char>>{
            {1,2},{41,4},{853,4},{7716,2},{4559,3},{1875,1},{4162,5},{1504,6},
            {22048,3},{22354,3}})glyphs[2*cid+1]=gid;
        face.replaceKey("/CIDToGIDMap",pdf.newStream(glyphs));
        if(name=="/Custom-H") {
            auto map=pdf.newStream("begincmap /CMapName /Custom-H def /GBKp-EUC-H usecmap "
                "1 begincidchar <8140> 4559 endcidchar endcmap");
            map.getDict().replaceKey("/CIDSystemInfo",info);
            map.getDict().replaceKey("/UseCMap",Obj::newName("/GBKp-EUC-H"));
            font.replaceKey("/Encoding",map);
        } else font.replaceKey("/Encoding",Obj::newName(name));
        if(!unicode.empty()) {
            auto map=cmap(pdf,unicode,true);
            if(!parent.empty())map.getDict().replaceKey("/UseCMap",Obj::newName(parent));
            font.replaceKey("/ToUnicode",map);
        }
    });
}
}

int large_page_cases(const std::string& filename)
{
    const auto original=[](const std::string& paints) {
        const auto data=gb_pdf("/GBKp-EUC-H",paints+" 0 g q 1 0 0 1 245 680 cm "+gb_show+" Q");
        auto pdf=QPDF::create();
        pdf->processMemoryFile("large scene",data.data(),data.size());
        auto page=pdf->getAllPages().front();
        page.replaceKey("/MediaBox",Obj::parse("[0 0 620 760]"));
        return native_form_fixture::write(*pdf);
    };
    // A diagonal through sample centres covers 10 of the 16 samples
    // on the tie. The even-odd hole starts on a sample in column 512.
    const auto bytes=original("0 0 1 rg 0 0 m 620 0 l 620 620 l h f "
        "1 0 0 rg 0 620 620 20 re 256.0625 620 10 20 re f*");
    CHECK(with_page(filename,bytes,[](quantapdf_page *page) {
        for(int alpha:{0,1}) {
            quantapdf_render_options options{144,0,0,{},alpha};
            quantapdf_bitmap *raw=nullptr;
            OK(quantapdf_render_page_with_options(page,&options,&raw));
            std::unique_ptr<quantapdf_bitmap,decltype(&quantapdf_drop_bitmap)> bitmap(raw,quantapdf_drop_bitmap);
            const unsigned char* pixels=nullptr;
            size_t size=0;
            int w,h,stride,components;
            OK(quantapdf_bitmap_dimensions(raw,&w,&h,&stride,&components));
            OK(quantapdf_bitmap_data(raw,&pixels,&size));
            CHECK(w==1240 && h==1520 && components==3+alpha && stride==w*components && size==size_t(stride*h));
            for(int y=0;y<h;++y)for(int x=0;x<w;++x) {
                const int u=h-1-y;
                const bool blue=u<=x,red=u>=1240 && u<1280 && (x<512 || x>=532);
                const bool black=x>=490 && x<682 && u>=1360 && u<1392 && ink((x-490)/2,(u-1360)/2);
                const int a=u==x?159:(red || blue || black)?255:0;
                const int bg=alpha?0:255-a;
                const auto p=pixels+y*stride+x*components;
                CHECK(p[0]==(red?255:bg) && p[1]==bg && p[2]==(blue?255:bg));
                CHECK(!alpha || p[3]==a);
            }
            // Narrow regions take the point sampler. Compare the same
            // physical pixels across two scan blocks and a partial glyph.
            options.clip_enabled=1;
            for(int start:{254,267,510}) {
                options.clip={double(start),0.0,double(start+5),760.0};
                quantapdf_bitmap *tile=nullptr;
                OK(quantapdf_render_page_with_options(page,&options,&tile));
                const unsigned char *data=nullptr;
                OK(quantapdf_bitmap_data(tile,&data,&size));
                CHECK(size==size_t(10*components*h));
                for(int row=0;row<h;++row)CHECK(std::memcmp(data+row*10*components,
                    pixels+row*stride+2*start*components,10*components)==0);
                quantapdf_drop_bitmap(tile);
            }
        }
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    // All five draws share a page budget. A late rejection publishes
    // no partial pixels and leaves subsequent region requests usable.
    std::string overdraw;
    for(int i=0;i<5;++i)overdraw+="0 0 620 760 re f ";
    return with_page(filename,original(overdraw),[](quantapdf_page *page) {
        quantapdf_render_options options{144,0,0,{},0};
        quantapdf_bitmap *bitmap=reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
        CHECK(quantapdf_render_page_with_options(page,&options,&bitmap)==QUANTAPDF_ERROR_UNSUPPORTED && !bitmap);
        options.clip_enabled=1;options.clip={0,0,16,16};
        OK(quantapdf_render_page_with_options(page,&options,&bitmap));
        quantapdf_drop_bitmap(bitmap);
        return EXIT_SUCCESS;
    });
}

int gb1_cases(const std::string& filename)
{
    // The half-width space in the first two CMaps is CID 7716 (U+2002).
    for(bool form:{false,true}) {
        for(const auto* name:{"/GB-EUC-H","/GBK-EUC-H"})
            CHECK(mixed(filename,gb_pdf(name,gb_show,form),"H\u2002中国一丁")==EXIT_SUCCESS);
        for(const auto* name:{"/GBpc-EUC-H","/GBKp-EUC-H","/GBK2K-H"})
            CHECK(mixed(filename,gb_pdf(name,gb_show,form))==EXIT_SUCCESS);
        for(const auto* name:{"/UniGB-UCS2-H","/UniGB-UTF16-H"})
            CHECK(mixed(filename,gb_pdf(name,uni_show,form))==EXIT_SUCCESS);
    }
    CHECK(mixed(filename,gb_pdf("/Identity-H",id_show))==EXIT_SUCCESS);
    CHECK(mixed(filename,gb_pdf("/Identity-H",id_show,false,
        "/Adobe-GB1-UCS2 usecmap 1 beginbfchar <0029> <0058> endbfchar",
        "/Adobe-GB1-UCS2"),"X 中国一丁")==EXIT_SUCCESS);
    CHECK(mixed(filename,gb_pdf("/Custom-H",
        "BT /F 16 Tf 2 Tw [<48208140> -125 <b9fa> 125 <d2bbb6a1>] TJ ET"))==EXIT_SUCCESS);
    // Explicit ToUnicode changes the text independently of the glyphs.
    CHECK(mixed(filename,gb_pdf("/GBK2K-H",
        "BT /F 16 Tf 2 Tw [<482081308436> -125 <b9fa> 125 <d2bbb6a1>] TJ ET",false,
        "3 begincodespacerange <00> <7f> <81308130> <fe39fe39> <8140> <fefe> endcodespacerange "
        "6 beginbfchar <48> <0048> <20> <0020> <81308436> <4e2d> <b9fa> <56fd> "
        "<d2bb> <4e00> <b6a1> <4e01> endbfchar"))==EXIT_SUCCESS);
    const auto observe=[&](const std::string& bytes,const std::string& expected,bool render=false) {
        return with_page(filename,bytes,[&](quantapdf_page *page) {
            if(render)CHECK(check_render(page)==EXIT_SUCCESS);
            quantapdf_text_page *text=nullptr;
            CHECK(check_text(page,expected,&text)==EXIT_SUCCESS);
            quantapdf_drop_text_page(text);
            return EXIT_SUCCESS;
        });
    };
    CHECK(observe(gb_pdf("/UniGB-UTF16-H",
        "BT /F 16 Tf 2 Tw [<00480020> -125 <d840dc87> -125 <56fd> 125 <4e004e01>] TJ ET"),
        "H \U00020087国一丁",true)==EXIT_SUCCESS);
    // Absent glyphs, variation sequences, and both ends of supplement 6.
    CHECK(observe(gb_pdf("/GBK2K-H","BT /F 16 Tf <8140fd9c8130843682358f339933fc39> Tj ET"),
        "\u4e02\u90ce\ufe00\u00a5\u9fa6\U0002ce93")==EXIT_SUCCESS);
    CHECK(observe(gb_pdf("/Identity-H","BT /F 16 Tf <ffff> Tj ET"),"\ufffd")==EXIT_SUCCESS);
    // Control code 00 selects the predefined notdef space for its advance.
    // It has no Unicode mapping and does not receive word spacing.
    CHECK(mixed(filename,gb_pdf("/GBKp-EUC-H",
        "BT /F 16 Tf 2 Tw [<4800> -125 <d6d0> -125 <b9fa> 125 <d2bbb6a1>] TJ ET"),
        "H\ufffd中国一丁")==EXIT_SUCCESS);
    CHECK(observe(gb_pdf("/GBKp-EUC-H",gb_show,false,
        "2 begincodespacerange <00> <80> <8140> <fefe> endcodespacerange "
        "1 beginbfchar <d6d0> <5b57> endbfchar"),"\ufffd\ufffd字\ufffd\ufffd\ufffd",true)==EXIT_SUCCESS);
    CHECK(rejected(filename,gb_pdf("/GBKp-EUC-H",gb_show,false,
        "1 begincodespacerange <00> <80> endcodespacerange 1 beginbfchar <48> <d800> endbfchar"),
        QUANTAPDF_ERROR_FORMAT,true)==EXIT_SUCCESS);
    for(const auto& [name,code]:std::initializer_list<std::pair<const char*,const char*>>{
        {"/GB-EUC-H","8140"},{"/GBK-EUC-H","81"},{"/GBK2K-H","813081"},
        {"/GBK2K-H","81308140"},{"/UniGB-UCS2-H","d840dc87"},
        {"/UniGB-UTF16-H","d840"},{"/UniGB-UTF16-H","d8400041"}})
        CHECK(rejected(filename,gb_pdf(name,std::string("BT /F 16 Tf <")+code+"> Tj ET"),
            QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    CHECK(rejected(filename,gb_pdf("/GBK-EUC-V",gb_show),QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    CHECK(rejected(filename,composite(gb_show,false,[](QPDF&,Obj font) {
        font.replaceKey("/Encoding",Obj::newName("/GBK-EUC-H"));
    }),QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

namespace {
std::string collection_pdf(std::string ordering,std::string name,std::string code,
                           unsigned cid,auto configure)
{
    return composite("BT /F 16 Tf <"+code+"> Tj ET",false,[&](QPDF& pdf,Obj font) {
        auto face=font.getKey("/DescendantFonts").getArrayItem(0);
        auto info=Obj::parse("<< /Registry (Adobe) /Ordering ("+ordering+") /Supplement 0 >>");
        face.replaceKey("/CIDSystemInfo",info);
        face.replaceKey("/DW",Obj::newInteger(1000));
        face.removeKey("/W");
        std::string glyphs(2u*(cid+1u),'\0');
        glyphs.back()=3;
        face.replaceKey("/CIDToGIDMap",pdf.newStream(glyphs));
        font.replaceKey("/Encoding",Obj::newName("/"+name));
        configure(pdf,font,face);
    });
}
}

int cjk_collection_cases(const std::string& filename)
{
    const auto unchanged=[](QPDF&,Obj,Obj){};
    // Big5, CNS plane 1, Shift JIS, EUC, JIS row-cell, UHC and Unicode
    // each encode 中. Only the expected collection CID has any ink.
    auto test=[&](const char *ordering,unsigned cid,const char *code,auto names) {
        for(const auto *name:names) {
            const auto bytes=collection_pdf(ordering,name,code,cid,unchanged);
            CHECK(with_page(filename,bytes,[](quantapdf_page *page) {
                quantapdf_text_page *text=nullptr;
                CHECK(check_text(page,"中",&text)==EXIT_SUCCESS);
                quantapdf_drop_text_page(text);
                quantapdf_bitmap *raw=nullptr;
                OK(quantapdf_render_page(page,&raw));
                std::unique_ptr<quantapdf_bitmap,decltype(&quantapdf_drop_bitmap)> bitmap(raw,quantapdf_drop_bitmap);
                const unsigned char *data=nullptr;
                size_t size=0;
                OK(quantapdf_bitmap_data(raw,&data,&size));
                CHECK(size==96*16*3);
                for(int y=0;y<16;++y)for(int x=0;x<96;++x) {
                    const int color=x<16 && ink(x+14,15-y)?0:255;
                    for(int c=0;c<3;++c)CHECK(data[3*(y*96+x)+c]==color);
                }
                return EXIT_SUCCESS;
            })==EXIT_SUCCESS);
        }
        return EXIT_SUCCESS;
    };
    using names=std::initializer_list<const char*>;
    CHECK(test("CNS1",661,"a4a4",names{"B5pc-H","HKscs-B5-H","ETen-B5-H","ETenms-B5-H"})==EXIT_SUCCESS);
    CHECK(test("CNS1",661,"8ea1c4e3",names{"CNS-EUC-H"})==EXIT_SUCCESS);
    CHECK(test("CNS1",661,"4e2d",names{"UniCNS-UCS2-H","UniCNS-UTF16-H"})==EXIT_SUCCESS);
    CHECK(test("Japan1",2980,"9286",names{"83pv-RKSJ-H","90ms-RKSJ-H","90msp-RKSJ-H",
        "90pv-RKSJ-H","Add-RKSJ-H","Ext-RKSJ-H"})==EXIT_SUCCESS);
    CHECK(test("Japan1",2980,"c3e6",names{"EUC-H"})==EXIT_SUCCESS);
    CHECK(test("Japan1",2980,"4366",names{"H"})==EXIT_SUCCESS);
    CHECK(test("Japan1",2980,"4e2d",names{"UniJIS-UCS2-H","UniJIS-UCS2-HW-H","UniJIS-UTF16-H"})==EXIT_SUCCESS);
    CHECK(test("Korea1",6922,"f1e9",names{"KSC-EUC-H","KSCms-UHC-H","KSCms-UHC-HW-H","KSCpc-EUC-H"})==EXIT_SUCCESS);
    CHECK(test("Korea1",6922,"4e2d",names{"UniKS-UCS2-H","UniKS-UTF16-H"})==EXIT_SUCCESS);
    for(const auto& [ordering,code,expected]:std::initializer_list<std::tuple<const char*,const char*,const char*>>{
        {"Japan1","046d","\u9022\U000e0100"},{"Korea1","2072","[10]"},{"CNS1","37beeeee","\u82b3\ufe00\ufffd"}}) {
        const auto bytes=collection_pdf(ordering,"Identity-H",code,0,unchanged);
        CHECK(with_page(filename,bytes,[&](quantapdf_page *page) {
            quantapdf_text_page *text=nullptr;
            CHECK(check_text(page,expected,&text)==EXIT_SUCCESS);
            quantapdf_drop_text_page(text);
            return EXIT_SUCCESS;
        })==EXIT_SUCCESS);
    }
    CHECK(rejected(filename,collection_pdf("CNS1","UniKS-UTF16-H","4e2d",661,unchanged),
        QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    CHECK(rejected(filename,collection_pdf("Japan1","90ms-RKSJ-H","92",2980,unchanged),
        QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

#ifdef _WIN32
int installed_cjk_cases(const std::string& filename)
{
    // Install only in this test process. The face is available by family
    // name while the PDF contains no program or contains a sparse subset.
    const auto path=std::filesystem::path(__FILE__).parent_path().parent_path()/
                    "fixtures"/"fonts"/"QuantaGrid.ttf";
    CHECK(AddFontResourceExW(path.c_str(),FR_PRIVATE,nullptr)==1);
    const auto editable_path=path.parent_path()/"QuantaGridEdit.ttf";
    CHECK(AddFontResourceExW(editable_path.c_str(),FR_PRIVATE,nullptr)==1);
    const auto run=[&] {
        for(bool editable:{false,true}) {
            auto bytes=gb_pdf("/UniGB-UTF16-H","BT /F 16 Tf <4e2d56fd> Tj ET");
            auto pdf=QPDF::create();
            pdf->processMemoryFile("installed subset",bytes.data(),bytes.size());
            auto font=pdf->getAllPages().front().getKey("/Resources").getKey("/Font").getKey("/F");
            auto face=font.getKey("/DescendantFonts").getArrayItem(0);
            face.removeKey("/CIDToGIDMap");
            face.getKey("/FontDescriptor").removeKey("/FontFile2");
            if(editable)face.replaceKey("/BaseFont",Obj::newName("/QuantaGridEdit-Regular"));
            CHECK(write_pdf(filename,native_form_fixture::write(*pdf)));
            quantapdf_document *doc=nullptr;
            quantapdf_pdf_edit *edit=nullptr;
            OK(quantapdf_open(filename.c_str(),nullptr,&doc));
            CHECK(std::remove(filename.c_str())==0);
            OK(quantapdf_pdf_edit_begin(doc,&edit));
            quantapdf_close(doc);
            // Hit the cell above the outline. The PDF ascent must be
            // available even when the glyph came from an installed face.
            quantapdf_pdf_redaction region{0,{7,0,9,.5}};
            quantapdf_output *out=nullptr;
            auto result=quantapdf_pdf_edit_export_redacted(edit,&region,1,&out);
            CHECK(result==(editable?QUANTAPDF_OK:QUANTAPDF_ERROR_UNSUPPORTED));
            if(editable) {
                const unsigned char *data=nullptr;size_t size=0;
                OK(quantapdf_output_data(out,&data,&size));
                CHECK(with_page(filename,std::string(reinterpret_cast<const char*>(data),size),
                    [](quantapdf_page *page) {
                        char *text=nullptr;size_t length=0;
                        OK(quantapdf_extract_text(page,&text,&length));
                        CHECK(std::string(text,length)=="国");
                        quantapdf_free(text);
                        return EXIT_SUCCESS;
                    })==EXIT_SUCCESS);
                quantapdf_drop_output(out);
            } else CHECK(!out);
            region.bounds={0,0,32,16};
            OK(quantapdf_pdf_edit_export_redacted(edit,&region,1,&out));
            quantapdf_drop_output(out);
            quantapdf_drop_pdf_edit(edit);
        }
        for(int mode:{0,1,2,3,4}) {
            const auto bytes=gb_pdf("/UniGB-UTF16-H",uni_show);
            auto pdf=QPDF::create();
            pdf->processMemoryFile("system CJK",bytes.data(),bytes.size());
            auto font=pdf->getAllPages().front().getKey("/Resources").getKey("/Font").getKey("/F");
            auto face=font.getKey("/DescendantFonts").getArrayItem(0);
            auto descriptor=face.getKey("/FontDescriptor");
            if(mode<2) {
                descriptor.removeKey("/FontFile2");
                face.removeKey("/CIDToGIDMap");
                if(mode==1)face.replaceKey("/Subtype",Obj::newName("/CIDFontType0"));
            } else if(mode==2) {
                auto data=face.getKey("/CIDToGIDMap").getStreamData(qpdf_dl_generalized);
                std::string map(reinterpret_cast<const char*>(data->getBuffer()),data->getSize());
                map[4559*2+1]=0; // 中 absent. Its PDF advance is still one em.
                face.replaceKey("/CIDToGIDMap",pdf->newStream(map));
            } else if(mode==3) {
                descriptor.getKey("/FontFile2").getDict().replaceKey("/Length1",Obj::newInteger(1));
            } else {
                descriptor.removeKey("/FontFile2");
                descriptor.replaceKey("/FontFile3",pdf->newStream("invalid"));
            }
            auto original=native_form_fixture::write(*pdf);
            if(mode<3)CHECK(mixed(filename,original)==EXIT_SUCCESS);
            else CHECK(with_page(filename,original,[&](quantapdf_page *page) {
                auto *bitmap=reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
                const auto status=quantapdf_render_page(page,&bitmap);
                CHECK(!bitmap && status==(mode==3?QUANTAPDF_ERROR_FORMAT:QUANTAPDF_ERROR_UNSUPPORTED));
                return EXIT_SUCCESS;
            })==EXIT_SUCCESS);
        }
        return EXIT_SUCCESS;
    };
    const int result=run();
    CHECK(RemoveFontResourceExW(editable_path.c_str(),FR_PRIVATE,nullptr));
    CHECK(RemoveFontResourceExW(path.c_str(),FR_PRIVATE,nullptr));
    return result;
}
#endif

int usecmap_cases(const std::string& filename)
{
    for(bool form:{false,true})CHECK(mixed(filename,inherited(form))==EXIT_SUCCESS);
    // A simple font still consumes one byte. The child replaces one
    // Unicode value and leaves the PDF widths and glyph names untouched.
    const auto simple=simple_ttf("BT /F 16 Tf 2 Tw <48a02048> Tj ET",true,
        [](QPDF& pdf,Obj font,Obj,std::string& program) {
            program=native_pdf_font_program(program,{},grid_post());
            font.replaceKey("/Encoding",Obj::parse(
                "<< /BaseEncoding /WinAnsiEncoding /Differences [160 /A 72 /gridMiddle] >>"));
            font.getKey("/Widths").setArrayItem(72-32,Obj::newInteger(1000));
            auto base=cmap(pdf,"1 begincodespacerange <00> <ff> endcodespacerange "
                "3 beginbfchar <48> <0041> <a0> <0048> <20> <0020> endbfchar",true,"/Base-U");
            font.replaceKey("/ToUnicode",derived(pdf,base,
                "/Base-U usecmap 1 beginbfrange <48> <48> [<4e2d>] endbfrange",true));
        });
    CHECK(grid_run(filename,simple)==EXIT_SUCCESS);
    // Identity-H is implicit for the unmodified codes. <0008> is
    // overridden by an absent CID, so notdef 9 must win over identity 8.
    CHECK(mixed(filename,original(
        "/Identity-H usecmap 2 begincidchar <0048> 6 <0008> 42 endcidchar "
        "1 beginnotdefchar <0008> 9 endnotdefchar",
        "BT /F 16 Tf 2 Tw [<00480007> -125 <0008> -125 <000a> 125 <000b000c>] TJ ET",
        "1 begincodespacerange <0000> <ffff> endcodespacerange "
        "3 beginbfchar <0048> <0048> <0007> <0020> <0008> <4e2d> endbfchar "
        "1 beginbfrange <000a> <000c> [<56fd> <4e00> <4e01>] endbfrange",
        false,"/UseCMap /Identity-H"))==EXIT_SUCCESS);
    const auto encoding_pdf=[](auto build) {
        return composite(show,false,[&](QPDF& pdf,Obj font) {
            font.replaceKey("/Encoding",build(pdf));
            font.replaceKey("/ToUnicode",cmap(pdf,unicode_map,true));
        });
    };
    // Inherit a notdef range, override a single notdef entry and keep
    // the valid parent CID for H even when a child adds a notdef for it.
    CHECK(mixed(filename,encoding_pdf([](QPDF& pdf) {
        auto parent=cmap(pdf,encoding+"1 beginnotdefrange <8140> <8141> 10 endnotdefrange "
            "1 beginnotdefchar <0020> 8 endnotdefchar",false,"/Base-H");
        return derived(pdf,parent,"2 begincidchar <8141> 42 <0020> 42 endcidchar "
            "2 beginnotdefchar <0020> 9 <48> 11 endnotdefchar",false);
    }))==EXIT_SUCCESS);

    const auto chain=[&](int levels) {
        return encoding_pdf([&](QPDF& pdf) {
            auto map=cmap(pdf,encoding,false,"/Base-H");
            for(int i=1;i<levels;++i)map=derived(pdf,map,"",false,"/Map"+std::to_string(i));
            return map;
        });
    };
    CHECK(mixed(filename,chain(5))==EXIT_SUCCESS);
    CHECK(rejected(filename,chain(6),QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    for(bool unicode:{false,true}) {
        const auto try_map=[&](auto make,quantapdf_status expected) {
            const auto bytes=composite(show,false,[&](QPDF& pdf,Obj font) {
                font.replaceKey(unicode?"/Encoding":"/ToUnicode",cmap(pdf,unicode?encoding:unicode_map,!unicode));
                auto parent=cmap(pdf,unicode?unicode_map:encoding,unicode,"/Base");
                font.replaceKey(unicode?"/ToUnicode":"/Encoding",make(pdf,parent));
            });
            return rejected(filename,bytes,expected,unicode);
        };
        for(const auto *delta:{"/Wrong usecmap","/Base usecmap /Base usecmap",
                              "1 begincodespacerange <01> <7f> endcodespacerange",
                              unicode?"1 beginbfchar <48> <0048> endbfchar /Base usecmap":
                                      "1 begincidchar <48> 6 endcidchar /Base usecmap",
                              unicode?"2 beginbfchar <48> <0048> <48> <0049> endbfchar":
                                      "2 begincidchar <48> 6 <48> 7 endcidchar",
                              unicode?"1 beginbfchar <8142> <0048> endbfchar":
                                      "1 begincidchar <8142> 6 endcidchar"}) {
            CHECK(try_map([&](QPDF& pdf,Obj parent) {
                return derived(pdf,parent,delta,unicode);
            },QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
        }
        for(bool direct:{true,false}) {
            CHECK(try_map([&](QPDF& pdf,Obj) {
                auto child=cmap(pdf,"",unicode);
                auto parent=direct?child:derived(pdf,child,"",unicode,"/Cycle");
                child.getDict().replaceKey("/UseCMap",parent);
                return child;
            },QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
        }
        CHECK(try_map([&](QPDF& pdf,Obj) {
            return derived(pdf,Obj::newInteger(1),"",unicode);
        },QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
        CHECK(try_map([&](QPDF& pdf,Obj) {
            return derived(pdf,Obj::newName(unicode?"/Identity-H":"/B5pc-H"),"",unicode);
        },unicode?QUANTAPDF_ERROR_UNSUPPORTED:QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    }
    CHECK(rejected(filename,encoding_pdf([](QPDF& pdf) {
        auto base=cmap(pdf,encoding,false,"/Base-H");
        base.getDict().replaceKey("/WMode",Obj::newInteger(1));
        return derived(pdf,base,"",false);
    }),QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    CHECK(rejected(filename,encoding_pdf([](QPDF& pdf) {
        auto base=cmap(pdf,encoding,false,"/Base-H");
        base.getDict().getKey("/CIDSystemInfo").replaceKey("/Ordering",Obj::newString("Other"));
        return derived(pdf,base,"",false);
    }),QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    // A shadowed entry still costs work and counts towards the chain limit.
    CHECK(rejected(filename,encoding_pdf([](QPDF& pdf) {
        auto base=cmap(pdf,"1 begincodespacerange <0000> <ffff> endcodespacerange "
            "1 begincidrange <0000> <ffff> 0 endcidrange",false,"/Base-H");
        return derived(pdf,base,"1 begincidchar <0048> 6 endcidchar",false);
    }),QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

int glyph_name_cases(const std::string& filename)
{
    // Symbol, cmap and post lookup all paint the same independent pixel grid.
    // "A" has no Unicode cmap entry in this font, but post maps it to H.
    const std::string custom="160 /A 72 /gridMiddle";
    CHECK(grid_run(filename,named_grid(custom))==EXIT_SUCCESS);
    CHECK(grid_run(filename,named_grid(custom,grid_post(),false,true),false)==EXIT_SUCCESS);
    CHECK(grid_run(filename,named_grid("160 /H 72 /uni4E2D",grid_post(),false,true))==EXIT_SUCCESS);

    // The post table is only required for a glyph the Unicode cmap cannot select.
    auto damaged=grid_post();
    damaged.pop_back();
    CHECK(grid_run(filename,named_grid("72 /u4E2D 160 /H.alt",damaged,false))==EXIT_SUCCESS);
    const auto malformed=[&](const std::string& post) {
        return with_page(filename,named_grid(custom,post),[](quantapdf_page *page) {
            quantapdf_bitmap *bitmap=reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
            CHECK(quantapdf_render_page(page,&bitmap)==QUANTAPDF_ERROR_FORMAT && !bitmap);
            quantapdf_text_page *text=nullptr;
            CHECK(check_text(page,"中H 中",&text)==EXIT_SUCCESS);
            quantapdf_drop_text_page(text);
            return EXIT_SUCCESS;
        });
    };
    CHECK(malformed(damaged)==EXIT_SUCCESS);
    auto mismatch=grid_post();
    mismatch[33]=6;
    CHECK(malformed(mismatch)==EXIT_SUCCESS);
    auto duplicate=grid_post();
    duplicate[36]=1;duplicate[37]=3; // GIDs 1 and 3 now both name gridMiddle
    CHECK(malformed(duplicate)==EXIT_SUCCESS);
    // A malformed cmap reference to H must not turn into a successful
    // lookup of the H name in the original post table.
    const auto bad_cmap=simple_ttf("BT /F 16 Tf (H) Tj ET",true,
        [](QPDF&,Obj,Obj,std::string& program) {
            std::string table;
            words(table,{0,1, 3,1,0,12});
            auto sub=symbol_segments(0);
            sub[35]=char(0xc0); // 72 + 0xffc0 -> GID 8, outside QuantaGrid
            program=native_pdf_font_program(program,table+sub);
        });
    CHECK(with_page(filename,bad_cmap,[](quantapdf_page *page) {
        quantapdf_bitmap *bitmap=nullptr;
        CHECK(quantapdf_render_page(page,&bitmap)==QUANTAPDF_ERROR_FORMAT && !bitmap);
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    for(auto bad:{"72 /H 72 /space","71 /H /space 72 /A","255 /H /space",
                  "256 /H","/H","72 73 /H","72 /H 73","72 (H)"})
        CHECK(rejected(filename,named_grid(bad),QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    for(auto bad:{"72 /unknown","72 /uniD800","72 /u110000","72 /uni4e2d","72 /A_unknown"})
        CHECK(rejected(filename,named_grid(bad,grid_post(),false),
              QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);

    // A single remapped byte may contribute several Unicode scalars but
    // advances only once, using its original width.
    const auto sequence=simple_ttf("BT /F 16 Tf <48494a4b4c4d4e> Tj ET",true,
        [](QPDF&,Obj font,Obj,std::string&) {
            font.replaceKey("/Encoding",Obj::parse("<< /BaseEncoding /WinAnsiEncoding "
                "/Differences [72 /f_f_i /uni00650301 /u1F642 /eacute /Euro /fi /A.alt] >>"));
            auto widths=font.getKey("/Widths");
            for(int code=73;code<=78;++code)widths.setArrayItem(code-32,Obj::newInteger(500));
        });
    CHECK(with_page(filename,sequence,[](quantapdf_page *page) {
        quantapdf_text_page *text=nullptr;
        CHECK(check_text(page,"ffie\u0301\U0001f642é€\ufb01A",&text)==EXIT_SUCCESS);
        quantapdf_search_result hit{};
        hit.struct_size=sizeof(hit);
        size_t count=0;
        OK(quantapdf_text_search(text,"ffi",&hit,1,&count));
        CHECK(count==1 && hit.quad.ul.x==0 && hit.quad.ur.x==12);
        OK(quantapdf_text_search(text,"A",&hit,1,&count));
        CHECK(count==1 && hit.quad.ul.x==52 && hit.quad.ur.x==60);
        quantapdf_drop_text_page(text);
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    // Core 14 observation uses the remapped AFM metric without Widths.
    const auto base14=simple_ttf("BT /F 10 Tf (Wi) Tj ET",true,
        [](QPDF&,Obj font,Obj,std::string&) {
            font.replaceKey("/Subtype",Obj::newName("/Type1"));
            font.replaceKey("/BaseFont",Obj::newName("/Helvetica"));
            font.replaceKey("/Encoding",Obj::parse(
                "<< /BaseEncoding /WinAnsiEncoding /Differences [87 /i 105 /W] >>"));
            for(auto key:{"/Widths","/FirstChar","/LastChar","/FontDescriptor"})font.removeKey(key);
        });
    CHECK(with_page(filename,base14,[](quantapdf_page *page) {
        quantapdf_text_page *text=nullptr;
        CHECK(check_text(page,"iW",&text)==EXIT_SUCCESS);
        quantapdf_search_result hit{};
        hit.struct_size=sizeof(hit);
        size_t count=0;
        OK(quantapdf_text_search(text,"W",&hit,1,&count));
        CHECK(count==1 && hit.quad.ul.x>2.21 && hit.quad.ul.x<2.23 &&
              hit.quad.ur.x>11.65 && hit.quad.ur.x<11.67);
        quantapdf_drop_text_page(text);
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

int symbol_ttf_cases(const std::string& filename)
{
    CHECK(grid_run(filename,symbol_byte_limits(),false)==EXIT_SUCCESS);
    auto mac=symbol_bytes();
    CHECK(grid_run(filename,symbol_font("",mac,true,false))==EXIT_SUCCESS);
    CHECK(grid_run(filename,symbol_font("",symbol_trimmed(0),true,true))==EXIT_SUCCESS);
    CHECK(grid_run(filename,symbol_font(symbol_trimmed(0xf100),"",true,false))==EXIT_SUCCESS);
    CHECK(grid_run(filename,symbol_font(symbol_segments(0),"",true,false,32))==EXIT_SUCCESS);
    CHECK(grid_run(filename,symbol_font(symbol_segments(0xf000),"",false,true),false)==EXIT_SUCCESS);
    // The Macintosh table deliberately disagrees with the preferred table.
    mac[6+72]=5;
    for(unsigned prefix:{0u,0xf000u,0xf100u,0xf200u})
        CHECK(grid_run(filename,symbol_font(symbol_segments(prefix),mac,true,true))==EXIT_SUCCESS);
    const auto reject=[&](const std::string& win,quantapdf_status expected,int flags=4) {
        return with_page(filename,symbol_font(win,mac,true,false,flags),[&](quantapdf_page *page) {
            quantapdf_bitmap *bitmap=reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
            CHECK(quantapdf_render_page(page,&bitmap)==expected && bitmap==nullptr);
            return EXIT_SUCCESS;
        });
    };
    CHECK(reject(symbol_segments(0xf300),QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    CHECK(reject(symbol_segments(0),QUANTAPDF_ERROR_FORMAT,36)==EXIT_SUCCESS);
    auto mixed=symbol_segments(0xf000);
    mixed[18]=mixed[28]=char(0xf1); // last real segment is in another range
    CHECK(reject(mixed,QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    auto bad_range=symbol_segments(0);
    bad_range[45]=6; // points beyond glyphIdArray
    CHECK(reject(bad_range,QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    auto truncated=symbol_trimmed(0);
    truncated.pop_back();
    CHECK(reject(truncated,QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    auto missing=symbol_segments(0);
    missing[48]=missing[49]=0; // glyph 0 stays missing even with idDelta
    CHECK(reject(missing,QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    auto invalid=symbol_segments(0xf200);
    invalid[49]=6; // 6 + idDelta maps past the last glyph
    CHECK(reject(invalid,QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    auto bad_bytes=symbol_bytes();
    bad_bytes[6+255]=7; // even an unused byte must stay within numGlyphs
    CHECK(reject(bad_bytes,QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    auto bad_trimmed=symbol_trimmed(0xf000);
    bad_trimmed.back()=7;
    CHECK(reject(bad_trimmed,QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

int winansi_ttf_cases(const std::string& filename)
{
    CHECK(simple_roboto(filename,false)==EXIT_SUCCESS);
    CHECK(simple_roboto(filename,true)==EXIT_SUCCESS);
    CHECK(simple_grid(filename)==EXIT_SUCCESS);
    const auto reject=[&](auto change,quantapdf_status expected) {
        const auto bytes=simple_ttf("0 0 1 1 re f BT /F 16 Tf (H) Tj ET",true,change);
        return with_page(filename,bytes,[&](quantapdf_page *page) {
            quantapdf_bitmap *bitmap=reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
            CHECK(quantapdf_render_page(page,&bitmap)==expected && bitmap==nullptr);
            return EXIT_SUCCESS;
        });
    };
    CHECK(reject([](QPDF&,Obj font,Obj,std::string&) {
        font.replaceKey("/Encoding",Obj::parse("<< /BaseEncoding /WinAnsiEncoding /Differences [72 /A] >>"));
    },QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    CHECK(reject([](QPDF&,Obj,Obj desc,std::string&) {
        desc.replaceKey("/Flags",Obj::newInteger(4));
    },QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    CHECK(reject([](QPDF& pdf,Obj,Obj,std::string&) {
        // Z has no glyph. Do not substitute a system font after drawing H.
        auto page=pdf.getAllPages().front();
        page.replaceKey("/Contents",pdf.newStream("BT /F 16 Tf (HZ) Tj ET"));
    },QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    CHECK(reject([](QPDF&,Obj font,Obj,std::string&) {
        font.replaceKey("/LastChar",Obj::newInteger(254));
    },QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    CHECK(reject([](QPDF&,Obj,Obj,std::string& bytes) {
        bytes=native_pdf_font_program(bytes);
    },QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    CHECK(reject([](QPDF&,Obj,Obj,std::string& bytes) {
        // Corrupt the unused last offset of the seven-glyph short loca.
        const auto u16=[&](size_t at) {return (unsigned char)bytes.at(at)*256u+(unsigned char)bytes.at(at+1u);};
        for(unsigned i=0;i<u16(4u);++i) {
            const size_t at=12u+16u*i;
            if(bytes.compare(at,4u,"loca")==0) {
                const size_t loca=u16(at+8u)*65536u+u16(at+10u);
                bytes.at(loca+14u)=char(0xff);
            }
        }
    },QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

int cjk_cases(const std::string& filename)
{
    for(bool form:{false,true})CHECK(mixed(filename,original(encoding,show,unicode_map,form))==EXIT_SUCCESS);
    CHECK(reused_outlines(filename)==EXIT_SUCCESS);
    CHECK(undefined_codes(filename)==EXIT_SUCCESS);
    CHECK(rejected(filename,original(encoding,show,""),QUANTAPDF_ERROR_UNSUPPORTED,true)==EXIT_SUCCESS);
    CHECK(rejected(filename,original(encoding,show,spaces+"1 beginbfchar <48> <d800> endbfchar"),
        QUANTAPDF_ERROR_FORMAT,true)==EXIT_SUCCESS);
    for(const auto *bad:{"<48f080>","<488142>","<488200>","<48ff>","<48ffffff>","[<4881> <40>]"}) {
        const std::string text=std::string("BT /F 16 Tf <48> Tj ")+bad+(bad[0]=='['?" TJ ET":" Tj ET");
        CHECK(rejected(filename,original(encoding,text),QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    }
    for(const auto *bad:{"1 begincidchar <48> 10 endcidchar",
                         "1 begincidrange <8141> <8140> 0 endcidrange",
                         "1 begincidrange <8240> <8241> 65535 endcidrange",
                         "1 begincidchar <8142> 10 endcidchar",
                         "1 begincidchar <8240> 12 endcidrange",
                         "1 begincodespacerange <81> <82> endcodespacerange",
                         "1 begincodespacerange <9102> <9201> endcodespacerange"})
        CHECK(rejected(filename,original(encoding+bad),QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    for(const auto *bad:{"/WMode 1 def","/Other usecmap","1 beginbfchar <01> <0041> endbfchar",
                         "1 begincodespacerange <9181000000> <9182000000> endcodespacerange",
                         "0 { 1 begincidchar <01> 9 endcidchar } repeat"})
        CHECK(rejected(filename,original(encoding+bad),QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    for(const auto *extra:{"/WMode 1","/UseCMap /Identity-V"})
        CHECK(rejected(filename,original("",show,unicode_map,false,extra),
            QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    for(const auto *extra:{"/WMode (0)","/Type /Font","/CMapName /Different","/UseCMap /Identity-H",
        "/CIDSystemInfo << /Registry (Quanta) /Ordering (Different) /Supplement 0 >>"})
        CHECK(rejected(filename,original(encoding,show,unicode_map,false,extra),
            QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    CHECK(rejected(filename,original(encoding+std::string(1024u*1024u,' ')),
        QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    CHECK(rejected(filename,original("1 begincodespacerange <00000000> <ffffffff> endcodespacerange "
        "1 beginnotdefrange <00000000> <ffffffff> 1 endnotdefrange"),
        QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

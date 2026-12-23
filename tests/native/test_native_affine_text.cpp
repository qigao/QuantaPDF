#include <quantapdf/quantapdf.h>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "native_page_text_fixture.h"
#include "native_form_fixture.h"

#define CHECK(e) do { if(!(e)) { \
    std::fprintf(stderr,"Native affine text failed at %d: %s\n",__LINE__,#e); \
    return EXIT_FAILURE; \
} } while(0)
#define OK(e) CHECK((e)==QUANTAPDF_OK)

bool write_pdf(const std::string& filename,const std::string& content);

namespace {
using Obj=QPDFObjectHandle;
std::string original(const std::string& content,unsigned turn,bool form,bool portrait=false,bool image=false)
{
    const auto font=native_ttf_fixture();
    auto pdf=QPDF::create();
    pdf->processMemoryFile("Transformed CID text",font.data(),font.size());
    auto page=pdf->getAllPages().front();
    page.getKey("/Resources").replaceKey("/ExtGState",Obj::parse(
        "<< /Alpha << /CA .5 /ca .25 /TK false >> /Knockout << /CA .5 >> "
        "/Both << /CA .5 /ca .25 >> /Opaque << /ca 1 >> /Clear << /CA 0 >> >>"));
    if(portrait)page.replaceKey("/MediaBox",Obj::parse("[0 0 64 128]"));
    page.replaceKey("/Rotate",Obj::newInteger(turn));
    if(form) {
        auto tile=native_form_fixture::stream(*pdf,content,
            "<< /Subtype /Form /BBox [-10 -10 100 80] /Matrix [1 -.25 .5 1 16 12] >>");
        auto resources=page.getKey("/Resources");
        auto local=Obj::newDictionary();
        local.replaceKey("/Font",resources.getKey("/Font"));
        tile.getDict().replaceKey("/Resources",local);
        auto objects=Obj::newDictionary();
        objects.replaceKey("/Text",tile);
        resources.replaceKey("/XObject",objects);
        page.replaceKey("/Contents",pdf->newStream("/Text Do"));
    } else page.replaceKey("/Contents",pdf->newStream(content));
    if(image) {
        auto objects=Obj::newDictionary();
        objects.replaceKey("/Black",native_form_fixture::stream(*pdf,std::string(1,'\0'),
            "<< /Subtype /Image /Width 1 /Height 1 /ColorSpace /DeviceGray /BitsPerComponent 8 >>"));
        page.getKey("/Resources").replaceKey("/XObject",objects);
    }
    return native_form_fixture::write(*pdf);
}

int render(const std::string& filename,const std::string& bytes,unsigned dpi,
           std::vector<unsigned char>& result,bool region=false,bool alpha=false)
{
    CHECK(write_pdf(filename,bytes));
    quantapdf_document *document=nullptr;
    quantapdf_page *page=nullptr;
    OK(quantapdf_open(filename.c_str(),nullptr,&document));
    CHECK(std::remove(filename.c_str())==0);
    OK(quantapdf_load_page(document,0,&page));
    quantapdf_close(document);
    quantapdf_bitmap *bitmap=nullptr;
    quantapdf_render_options options{float(dpi),0,0,{},alpha?1:0};
    if(region)options={72,90,1,{36,12,56,36},1};
    OK(quantapdf_render_page_with_options(page,&options,&bitmap));
    quantapdf_drop_page(page);
    const unsigned char *data=nullptr;
    size_t size=0;
    OK(quantapdf_bitmap_data(bitmap,&data,&size));
    result.assign(data,data+size);
    quantapdf_drop_bitmap(bitmap);
    return EXIT_SUCCESS;
}

int pixels(const std::string& filename,const std::string& bytes,unsigned dpi,
           const std::vector<unsigned char>& reference,bool region=false)
{
    std::vector<unsigned char> result;
    CHECK(render(filename,bytes,dpi,result,region)==EXIT_SUCCESS);
    const auto *data=result.data();
    const auto size=result.size();
    if(region) {
        // Crop on the physical page grid, then turn the 20x24 region clockwise.
        CHECK(size==20*24*4 && reference.size()==128*64*4);
        for(size_t y=0;y<24;++y)for(size_t x=0;x<20;++x) {
            const auto *pixel=data+(x*24+23-y)*4;
            CHECK(std::memcmp(pixel,reference.data()+((12+y)*128+36+x)*4,4)==0);
        }
    } else {
        CHECK(size==reference.size());
        for(size_t i=0;i<size;++i)if(data[i]!=reference[i]) {
            std::fprintf(stderr,"affine glyph %u dpi, byte %zu: %u expected %u\n",
                dpi,i,unsigned(data[i]),unsigned(reference[i]));
            return EXIT_FAILURE;
        }
    }
    return EXIT_SUCCESS;
}

int mirrored_spacing(const std::string& filename,bool invisible=false)
{
    // A 12pt word gap advances left. The logical string still reads H e.
    const auto bytes=original(std::string(invisible?"3 Tr ":"")+
        "BT /F 24 Tf -100 Tz 100 20 Td [<002d> -500 <004a>] TJ ET",0,false);
    if(invisible)CHECK(pixels(filename,bytes,72,std::vector<unsigned char>(128*64*3,255))==EXIT_SUCCESS);
    CHECK(write_pdf(filename,bytes));
    quantapdf_document *document=nullptr;
    quantapdf_page *page=nullptr;
    OK(quantapdf_open(filename.c_str(),nullptr,&document));
    CHECK(std::remove(filename.c_str())==0);
    OK(quantapdf_load_page(document,0,&page));
    char *utf8=nullptr;
    size_t n=0;
    OK(quantapdf_extract_text(page,&utf8,&n));
    CHECK(std::string(utf8,n)=="H e");
    quantapdf_free(utf8);
    quantapdf_text_page *text=nullptr;
    OK(quantapdf_extract_structured_text(page,&text));
    quantapdf_drop_page(page);
    quantapdf_close(document);
    quantapdf_text_line_info line{};
    line.struct_size=sizeof(line);
    OK(quantapdf_text_get_line_info(text,0,0,&line));
    CHECK(line.direction_x==-1 && line.direction_y==0);
    quantapdf_search_result result{};
    result.struct_size=sizeof(result);
    OK(quantapdf_text_search(text,"H e",&result,1,&n));
    CHECK(n==1u && result.quad.ul.x==100);
    CHECK(std::abs(result.quad.ur.x-(100-24*(.713+.5+.530)))<.0001);
    quantapdf_drop_text_page(text);
    return EXIT_SUCCESS;
}

// Roboto's lowercase l is a rectangle. At 24pt the second l in the TJ
// below advances (243-190)*24/1000 points and overlaps the first stroke.
std::vector<unsigned char> stroked_letters(unsigned dpi,unsigned mode,bool knockout=false,bool alpha=false)
{
    const size_t width=(128*dpi+71)/72,height=(64*dpi+71)/72;
    const size_t channels=alpha?4u:3u;
    std::vector<unsigned char> result(width*height*channels,255);
    for(size_t y=0;y<height;++y)for(size_t x=0;x<width;++x) {
        auto *pixel=result.data()+channels*(y*width+x);
        auto paint=[&](unsigned channel,unsigned hits) {
            for(unsigned c=0;c<3;++c) {
                pixel[c]=static_cast<unsigned char>((pixel[c]*(16-hits)+(c==channel?255*hits:0)+8)/16);
            }
        };
        unsigned clip=0,red=0,blue=0;
        for(double offset:{0.0,1.272}) {
            unsigned fill=0,stroke=0;
            for(unsigned sy=0;sy<4;++sy)for(unsigned sx=0;sx<4;++sx) {
                const double xx=(8*x+2*sx+1)*9.0/dpi-offset,yy=(8*y+2*sy+1)*9.0/dpi;
                auto inside=[&](double pad) {
                    return xx>=13.828125-pad && xx<15.99609375+pad && yy>=26-pad && yy<44+pad;
                };
                const auto bit=1u<<(4*sy+sx);
                if(inside(0))fill|=bit;
                if(inside(.5) && !inside(-.5))stroke|=bit;
            }
            clip|=fill;
            if(mode==1 || mode==5)fill=0;
            if(knockout) {
                // Assign the final owner of each sample in PDF paint order.
                red=(red|fill)&~stroke;
                blue=(blue&~fill)|stroke;
            } else {
                paint(0,std::popcount(fill));
                paint(2,std::popcount(stroke));
            }
        }
        if(knockout) {
            // Fill alpha 1/4, stroke alpha 1/2. Units are 1/64 of a pixel.
            const unsigned r=std::popcount(red),b=2u*std::popcount(blue);
            const unsigned white=alpha?0u:64u-r-b;
            const unsigned total=white+r+b;
            if(alpha)pixel[3]=static_cast<unsigned char>((total*255u+32u)/64u);
            for(unsigned c=0;c<3;++c) {
                const unsigned color=white+(c==0?r:c==2?b:0);
                pixel[c]=static_cast<unsigned char>(total?(color*255u+total/2u)/total:0u);
            }
        }
        if(mode>=4)paint(1,std::popcount(clip));
    }
    return result;
}

int stroke_cases(const std::string& filename)
{
    const std::string ink="1 0 0 rg 0 0 1 RG ";
    for(unsigned mode:{1u,2u,5u,6u}) {
        const auto text=ink+"BT /F 24 Tf 12 20 Td "+std::to_string(mode)+
            " Tr [<0051> 190 <0051>] TJ ET "+(mode>=4?"/Opaque gs 0 1 0 rg 0 0 128 64 re f":"");
        const auto bytes=original(text,0,false);
        const auto translucent=original("/Both gs "+text,0,false);
        for(unsigned dpi:{72u,96u,144u}) {
            CHECK(pixels(filename,bytes,dpi,stroked_letters(dpi,mode))==EXIT_SUCCESS);
            CHECK(pixels(filename,translucent,dpi,stroked_letters(dpi,mode,true))==EXIT_SUCCESS);
            if(mode<=2) {
                std::vector<unsigned char> rgba;
                CHECK(render(filename,translucent,dpi,rgba,false,true)==EXIT_SUCCESS);
                CHECK(rgba==stroked_letters(dpi,mode,true,true));
            }
        }
    }
    // Same shape with distinct pen spaces. Only cm scales the stroke.
    const std::string rectangle="15.99609375 20 m 13.828125 20 l 13.828125 38 l 15.99609375 38 l h ";
    const std::string wide="31.9921875 20 m 27.65625 20 l 27.65625 38 l 31.9921875 38 l h ";
    const std::string show="BT /F 24 Tf 1 Tr 12 20 Td <0051> Tj ET";
    std::vector<unsigned char> expected;
    for(const auto *pen:{"1.5 w ","0 w ","[4 3] 1 d 1 J 2 j "}) {
        const std::string prefix=ink+pen;
        CHECK(render(filename,original(prefix+wide+"S",0,false),144,expected)==EXIT_SUCCESS);
        CHECK(pixels(filename,original(prefix+"BT /F 24 Tf 1 Tr 2 0 0 1 24 20 Tm <0051> Tj ET",0,false),
            144,expected)==EXIT_SUCCESS);
        const auto scaled=prefix+"2 0 0 1 0 0 cm ";
        CHECK(render(filename,original(scaled+rectangle+"S",0,false),144,expected)==EXIT_SUCCESS);
        CHECK(pixels(filename,original(scaled+show,0,false),144,expected)==EXIT_SUCCESS);
    }
    CHECK(render(filename,original(ink+rectangle+"S",90,true),96,expected)==EXIT_SUCCESS);
    CHECK(pixels(filename,original(ink+show,90,true),96,expected)==EXIT_SUCCESS);
    // TK false permits separate transparent paints even when glyphs overlap.
    const auto alpha=ink+"/Alpha gs ";
    CHECK(render(filename,original(alpha+rectangle+"B "+rectangle+"B",0,false),72,expected)==EXIT_SUCCESS);
    CHECK(pixels(filename,original(alpha+"BT /F 24 Tf 2 Tr 12 20 Td [<0051> 243 <0051>] TJ ET",0,false),
        72,expected)==EXIT_SUCCESS);
    CHECK(render(filename,original(ink+"/Knockout gs "+rectangle+"S",0,false),72,expected)==EXIT_SUCCESS);
    CHECK(pixels(filename,original(ink+"/Knockout gs "+show,0,false),72,expected)==EXIT_SUCCESS);
    CHECK(pixels(filename,original(ink+"/Knockout gs BT /F 24 Tf 1 Tr 12 20 Td "
        "<0051> Tj 1 0 0 1 12 20 Tm <0051> Tj ET",0,false),72,expected)==EXIT_SUCCESS);
    // With zero stroke opacity the covered samples still remove the fill.
    CHECK(render(filename,original(ink+"/Clear gs 2 w "+rectangle+"B",0,false),144,expected)==EXIT_SUCCESS);
    CHECK(pixels(filename,original(ink+"/Clear gs 2 w BT /F 24 Tf 2 Tr 12 20 Td <0051> Tj ET",0,false),
        144,expected)==EXIT_SUCCESS);
    CHECK(expected[3*(70*256+28)+1]==255u);
    CHECK(render(filename,original("BT /F 24 Tf 1 Tr 12 20 Td <0054> Tj ET",0,false),72,expected)==EXIT_SUCCESS);
    // Curved outer contour, counter edge and clear center of the lowercase o.
    CHECK(expected[3*(38*128+13)]<255 && expected[3*(38*128+15)]<255 && expected[3*(38*128+19)]==255);
    // Space the letters one em apart. The combined stroke must equal the
    // disjoint glyphs, including both counters and all curve subdivisions.
    const auto word=original(native_stroke_word,0,false);
    for(unsigned dpi:{72u,96u,144u}) {
        std::vector<unsigned char> letters;
        unsigned x=12;
        for(const char *code:{"002d","004a","0051","0051","0054"}) {
            const auto one=".5 w BT /F 12 Tf 1 Tr "+std::to_string(x)+" 20 Td <"+code+"> Tj ET";
            CHECK(render(filename,original(one,0,false),dpi,expected)==EXIT_SUCCESS);
            if(letters.empty())letters.assign(expected.size(),255);
            CHECK(letters.size()==expected.size());
            for(size_t i=0;i<expected.size();++i)letters[i]=std::min(letters[i],expected[i]);
            x+=12;
        }
        CHECK(pixels(filename,word,dpi,letters)==EXIT_SUCCESS);
    }
    return EXIT_SUCCESS;
}

int rejected(const std::string& filename,const std::string& content,quantapdf_status expected)
{
    CHECK(write_pdf(filename,original("0 0 1 1 re f BT /F 24 Tf "+content+" ET",0,false)));
    quantapdf_document *document=nullptr;
    quantapdf_page *page=nullptr;
    OK(quantapdf_open(filename.c_str(),nullptr,&document));
    CHECK(std::remove(filename.c_str())==0);
    OK(quantapdf_load_page(document,0,&page));
    quantapdf_bitmap *bitmap=reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
    CHECK(quantapdf_render_page(page,&bitmap)==expected && bitmap==nullptr);
    quantapdf_drop_page(page);
    quantapdf_close(document);
    return EXIT_SUCCESS;
}
}

int affine_text_cases(const std::string& filename)
{
    const std::string show=" [<002d004a> 120 <0051> -120 <00510054>] TJ ET";
    const auto direct=original("1 -.25 .5 1 16 12 cm BT /F 24 Tf 85 Tz 2 Ts .75 .5 -.25 1 8 12 Tm"+show,0,false);
    // A reflected first column cancels the negative horizontal scale,
    // including both positioning adjustments in the TJ array.
    const auto tile="BT /F 24 Tf -85 Tz 2 Ts -.75 -.5 -.25 1 8 12 Tm"+show;
    const auto nested=original(tile,0,true);
    for(unsigned dpi:{72u,96u,144u}) {
        const auto expected=native_page_text::reference("affine",dpi);
        CHECK(pixels(filename,direct,dpi,expected)==EXIT_SUCCESS);
        CHECK(pixels(filename,nested,dpi,expected)==EXIT_SUCCESS);
        if(dpi==72u)CHECK(pixels(filename,nested,dpi,
            native_page_text::rgba_reference("affine-alpha",dpi),true)==EXIT_SUCCESS);
        if(dpi==144u) {
            // The whole page spans exactly 256 pixels at this DPI and no
            // sample sits on a glyph edge. Reflect the reference about x=64pt.
            const auto reflected=original("q 69 26 20 19 re W n BT /F 24 Tf -85 Tz 2 Ts "
                "1 -.3125 -.25 1.0625 98 22 Tm"+show+" Q",0,false);
            std::vector<unsigned char> clipped(expected.size(),255);
            for(size_t y=38;y<76;++y)for(size_t x=138;x<178;++x)
                std::copy_n(expected.data()+3*(256*y+255-x),3,clipped.data()+3*(256*y+x));
            CHECK(pixels(filename,reflected,dpi,clipped)==EXIT_SUCCESS);
        }
    }
    CHECK(pixels(filename,original(tile,90,true),96,native_page_text::reference("affine",96,90))==EXIT_SUCCESS);
    for(unsigned turn:{90u,180u,270u}) {
        const std::string tm=turn==90?"0 -1 1 0 20 116":turn==180?"-1 0 0 -1 116 44":"0 1 -1 0 44 12";
        const auto bytes=original("BT /F 24 Tf "+tm+" Tm <002d004a005100510054> Tj ET",0,false,turn!=180);
        CHECK(pixels(filename,bytes,72,native_page_text::reference("hello",72,turn))==EXIT_SUCCESS);
    }
    CHECK(mirrored_spacing(filename)==EXIT_SUCCESS);
    for(const char *state:{"1 2 2 4 12 20 Tm","0 Tz","1 0 0 1 2000000 0 Tm"})
        CHECK(rejected(filename,std::string(state)+" <002d> Tj",QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

int text_mode_cases(const std::string& filename)
{
    const std::string begin="BT /F 24 Tf 12 20 Td ";
    const std::string hello="<002d004a005100510054> Tj ET ";
    const std::string clip=begin+"7 Tr <002d004a> Tj [<0051> 0 <00510054>] TJ ET ";
    const std::string fill="0 0 128 64 re f";
    CHECK(mirrored_spacing(filename,true)==EXIT_SUCCESS);
    for(unsigned dpi:{72u,96u,144u}) {
        const auto reference=native_page_text::reference("hello",dpi);
        CHECK(pixels(filename,original(clip+fill,0,false),dpi,reference)==EXIT_SUCCESS);
        // A second text object intersects the first. Painting the same
        // glyphs through that clip must preserve each original sample.
        CHECK(pixels(filename,original(clip+begin+hello+"0 Tr "+begin+hello,0,false),dpi,reference)==EXIT_SUCCESS);
        CHECK(pixels(filename,original(clip+"128 0 0 64 0 0 cm /Black Do",0,false,false,true),
            dpi,reference)==EXIT_SUCCESS);
    }
    const auto reference=native_page_text::reference("hello",72);
    CHECK(pixels(filename,original(clip+"64 w 0 32 m 128 32 l S",0,false),72,reference)==EXIT_SUCCESS);
    // No ink or clip at zero size. Character spacing still advances twice
    // and TJ numbers are scaled by the zero font size.
    const std::string zero="BT /F 0 Tf 8 20 Td 2 Tc [<002d> 250 <004a>] TJ 0 Tc /F 24 Tf ";
    CHECK(pixels(filename,original(zero+hello,0,false),72,reference)==EXIT_SUCCESS);
    CHECK(pixels(filename,original("7 Tr "+zero+hello+fill,0,false),72,reference)==EXIT_SUCCESS);
    CHECK(pixels(filename,original("BT /F 0 Tf 4 Tr <002d> Tj ET "+fill,0,false),
        72,std::vector<unsigned char>(128*64*3,0))==EXIT_SUCCESS);
    CHECK(write_pdf(filename,original("BT /F 0 Tf <002d> Tj ET",0,false)));
    quantapdf_document *document=nullptr;
    quantapdf_page *page=nullptr;
    OK(quantapdf_open(filename.c_str(),nullptr,&document));
    CHECK(std::remove(filename.c_str())==0);
    OK(quantapdf_load_page(document,0,&page));
    quantapdf_close(document);
    char *utf8=nullptr;
    size_t nbytes=0;
    OK(quantapdf_extract_text(page,&utf8,&nbytes));
    CHECK(std::string(utf8,nbytes)=="H");
    quantapdf_free(utf8);
    quantapdf_text_page *text=reinterpret_cast<quantapdf_text_page*>(uintptr_t(1));
    CHECK(quantapdf_extract_structured_text(page,&text)==QUANTAPDF_ERROR_UNSUPPORTED && text==nullptr);
    quantapdf_drop_page(page);
    auto tail=reference;
    for(size_t y=0;y<64;++y)std::fill_n(tail.data()+3*128*y,3*29,255);
    CHECK(pixels(filename,original(begin+"3 Tr <002d> Tj 0 Tr <004a005100510054> Tj ET",0,false),
        72,tail)==EXIT_SUCCESS);
    // The first glyph paints red. All five form one clip for the blue fill.
    // Use the independent glyph sample planes to resolve both paint rounds.
    const auto path=std::filesystem::path(__FILE__).parent_path()/"goldens"/"roboto-hello-72-m2b2i.mask16";
    std::ifstream file(path,std::ios::binary);
    const std::vector<unsigned char> masks{std::istreambuf_iterator<char>(file),{}};
    constexpr size_t area=128*64;
    CHECK(masks.size()==area*10);
    std::vector<unsigned char> color(area*3,255);
    for(size_t i=0;i<area;++i) {
        unsigned combined=0;
        for(size_t g=0;g<5;++g) {
            const size_t j=2*(g*area+i);
            combined|=unsigned(masks[j])|(unsigned(masks[j+1])<<8);
            if(g==0)color[3*i+1]=color[3*i+2]=static_cast<unsigned char>((255*(16-std::popcount(combined))+8)/16);
        }
        const unsigned n=std::popcount(combined);
        for(size_t c=0;c<3;++c)
            color[3*i+c]=static_cast<unsigned char>((color[3*i+c]*(16-n)+(c==2?255*n:0)+8)/16);
    }
    CHECK(pixels(filename,original("1 0 0 rg "+begin+"4 Tr <002d> Tj 7 Tr <004a005100510054> Tj ET "
        "0 0 1 rg "+fill,0,false),72,color)==EXIT_SUCCESS);
    // The two 'l' contours have identical bounds and opposite winding.
    const auto cancel=begin+"7 Tr <0051> Tj 1 0 0 -1 12 38 Tm <0051> Tj ET "+fill;
    const std::vector<unsigned char> blank(area*3,255);
    CHECK(pixels(filename,original(cancel,0,false),72,blank)==EXIT_SUCCESS);
    CHECK(pixels(filename,original(clip,0,false),72,blank)==EXIT_SUCCESS);
    auto restored=reference;
    std::fill_n(restored.data(),3,0);
    CHECK(pixels(filename,original("q "+clip+fill+" Q 0 63 1 1 re f",0,false),72,restored)==EXIT_SUCCESS);
    auto sliced=reference;
    for(size_t y=0;y<64;++y)std::fill_n(sliced.data()+3*(128*y+37),3*(128-37),255);
    CHECK(pixels(filename,original("0 0 37 64 re W n "+clip+fill,0,false),72,sliced)==EXIT_SUCCESS);
    const std::string form="BT /F 24 Tf 7 Tr -85 Tz 2 Ts -.75 -.5 -.25 1 8 12 Tm "
        "[<002d004a> 120 <0051> -120 <00510054>] TJ ET -10 -10 110 90 re f";
    CHECK(pixels(filename,original(form,0,true),72,
        native_page_text::rgba_reference("affine-clip-alpha",72),true)==EXIT_SUCCESS);
    CHECK(pixels(filename,original(form,90,true),96,
        native_page_text::reference("affine-clip",96,90))==EXIT_SUCCESS);
    for(const auto *state:{"7 Tr <002d> Tj 0 Tr","4 Tr 3 Tr","8 Tr","-1 Tr","3.5 Tr"})
        CHECK(rejected(filename,state,QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    CHECK(stroke_cases(filename)==EXIT_SUCCESS);
    CHECK(pixels(filename,original("BT /F 0 Tf 6 Tr <002d> Tj ET "+fill,0,false),
        72,std::vector<unsigned char>(128*64*3,0))==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

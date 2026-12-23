/* Device colors in path, text and saved graphics state. */
#include <quantapdf/quantapdf.h>
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFObjectHandle.hh>
#include <qpdf/QPDFWriter.hh>

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#define CHECK(e) do { if(!(e)) { \
    std::fprintf(stderr,"Native stroke-color failed line %d: %s\n", \
                 __LINE__,#e); return EXIT_FAILURE; \
} } while(0)
#define OK(e) CHECK((e)==QUANTAPDF_OK)

using Obj=QPDFObjectHandle;
static const char *const filename="native-original-stroke-color.pdf";

static bool write_pdf(const std::string& bytes)
{
    FILE *f=nullptr;
#ifdef _WIN32
    if(fopen_s(&f,filename,"wb")!=0)return false;
#else
    f=std::fopen(filename,"wb");
#endif
    if(f==nullptr)return false;
    const bool wrote=
        std::fwrite(bytes.data(),1u,bytes.size(),f)==bytes.size();
    return std::fclose(f)==0 && wrote;
}

static std::string original(const std::string& operators,
                            bool with_image,int quarters,int rotation)
{
    auto pdf=QPDF::create();
    pdf->emptyPDF();
    auto pages=pdf->getRoot().getKey("/Pages");
    auto page=pdf->makeIndirectObject(
        Obj::parse("<< /Type /Page /MediaBox [0 0 32 24] >>"));
    page.replaceKey("/Parent",pages);
    page.replaceKey("/UserUnit",Obj::parse(
        std::to_string((double)quarters/4.0)));
    page.replaceKey("/Rotate",Obj::newInteger(rotation));
    pages.replaceKey("/Kids",Obj::newArray({page}));
    pages.replaceKey("/Count",Obj::newInteger(1));
    if(!operators.empty())
        page.replaceKey("/Contents",pdf->newStream(operators));
    auto resources=Obj::parse("<< /ColorSpace << /Inks /DeviceCMYK /Loop /Loop >> "
                              "/ExtGState << /Half << /CA .5 /ca .25 >> >> >>");
    page.replaceKey("/Resources",resources);
    if(with_image) {
        const std::string pixels(
            "\xff\0\0\0\xff\0\0\0\xff\xff\xff\0",12);
        auto image=pdf->newStream(pixels);
        auto dict=image.getDict();
        dict.replaceKey("/Type",Obj::newName("/XObject"));
        dict.replaceKey("/Subtype",Obj::newName("/Image"));
        dict.replaceKey("/Width",Obj::newInteger(2));
        dict.replaceKey("/Height",Obj::newInteger(2));
        dict.replaceKey("/BitsPerComponent",Obj::newInteger(8));
        dict.replaceKey("/ColorSpace",Obj::newName("/DeviceRGB"));
        auto objects=Obj::newDictionary();
        objects.replaceKey("/I",image);
        resources.replaceKey("/XObject",objects);
    }
    QPDFWriter writer(*pdf);
    writer.setOutputMemory();
    writer.write();
    const auto blob=writer.getBufferSharedPointer();
    return std::string(
        reinterpret_cast<const char*>(blob->getBuffer()),blob->getSize());
}

static int render(const std::string& bytes,int quarters,int rotation,
                  int dpi,std::vector<unsigned char>& rgb,bool alpha=false)
{
    CHECK(write_pdf(bytes));
    quantapdf_context *context=nullptr;
    quantapdf_document *doc=nullptr;
    quantapdf_page *page=nullptr;
    quantapdf_bitmap *bitmap=nullptr;
    OK(quantapdf_context_create(&context));
    OK(quantapdf_open_with_context(
        context,filename,nullptr,&doc));
    CHECK(std::remove(filename)==0);
    OK(quantapdf_load_page(doc,0,&page));
    quantapdf_render_options opts{};
    opts.dpi=(float)dpi;
    opts.alpha=alpha;
    CHECK(quantapdf_render_page_with_options(
        page,&opts,&bitmap)==QUANTAPDF_OK && bitmap!=nullptr);
    int width=0,height=0,stride=0,channels=0;
    const unsigned char *pixels=nullptr;
    size_t bytes_count=0u;
    OK(quantapdf_bitmap_dimensions(
        bitmap,&width,&height,&stride,&channels));
    OK(quantapdf_bitmap_data(bitmap,&pixels,&bytes_count));
    const int sw=(rotation==90)?24:32;
    const int sh=(rotation==90)?32:24;
    const int expected_w=(sw*quarters*dpi+287)/288;
    const int expected_h=(sh*quarters*dpi+287)/288;
    CHECK(width==expected_w && height==expected_h &&
          stride==width*channels && channels==(alpha?4:3) && pixels!=nullptr &&
          bytes_count==(size_t)stride*(size_t)height);
    rgb.assign(pixels,pixels+bytes_count);
    quantapdf_drop_page(page);
    quantapdf_close(doc);
    quantapdf_drop_context(context);
    /* Public Bitmap owns the bytes independently of retired input handles. */
    const unsigned char *retained=nullptr;
    size_t retained_size=0u;
    OK(quantapdf_bitmap_data(bitmap,&retained,&retained_size));
    CHECK(retained!=nullptr && retained_size==rgb.size() &&
          std::memcmp(retained,rgb.data(),retained_size)==0);
    quantapdf_drop_bitmap(bitmap);
    return EXIT_SUCCESS;
}

struct case_data {
    const char *plain;
    const char *decorated;
    bool image;
    bool blank;
};
static const case_data cases[]={
    {"4 4 8 6 re S","0 0 0 1 K 4 4 8 6 re S",false,false},
    {"1 0 0 rg 4 4 8 6 re f","0 0 0 1 K 0 1 1 0 k 4 4 8 6 re f",false,false},
    {"0 .5 .75 rg 4 5 8 2 re f",
     "1 .25 0 .25 K 2 w 4 6 m 12 6 l S",false,false},
    {"0 1 1 RG 1 0 0 rg 4 4 8 6 re B*",
     "1 0 0 0 K 0 1 1 0 k 4 4 8 6 re B*",false,false},
    {"0 .5 .75 RG .75 .5 0 rg /Half gs 2 w 4 4 8 6 re B",
     "/Half gs 2 w 1 .25 0 .25 K 0 .25 1 .25 k 4 4 8 6 re B",false,false},
    {"0 0 1 RG 1 0 0 rg 4 4 8 6 re B",
     "/Inks CS /DeviceCMYK cs q 0 G 1 g BT ET Q 1 1 0 0 SCN 0 1 1 0 sc 4 4 8 6 re B",false,false},
    {"0 0 1 RG 1 0 0 rg 4 4 8 6 re B",
     "0 0 0 1 K 0 0 0 1 k BT 1 1 0 0 SC 0 1 1 0 scn ET 4 4 8 6 re B",false,false},
    {"1 0 1 RG 0 .5 .75 rg 4 4 8 6 re B",
     "BT /DeviceCMYK CS /Inks cs 0 1 0 0 SC 1 .25 0 .25 scn ET 4 4 8 6 re B",false,false},
    {"4 4 8 6 re B","1 0 0 RG 0 1 0 rg /DeviceCMYK CS /Inks cs 4 4 8 6 re B",false,false},
    {"0 1 0 RG 0 0 1 rg 4 4 8 6 re B",
     "1 0 1 0 K 1 1 0 0 k q 0 G 1 g BT ET Q 4 4 8 6 re B",false,false},
    {"0 .5 .75 RG [2 1] 0 d 4 5 m 4 18 20 18 20 5 c S",
     "BT ET 1 .25 0 .25 K [2 1] 0 d 4 5 m 4 18 20 18 20 5 c S",false,false},
    {"1 0 0 rg 4 4 8 6 re f","1 0 0 rg 4 4 8 6 re f 0 0 0 1 K 0 1 1 0 k",false,false},
    {"","0 0 0 RG /DeviceCMYK cs",false,true},
    {"4 4 8 6 re S","0 G 4 4 8 6 re S",false,false},
    {"0.25 0.5 1 rg 4 5 8 2 re f",
     "0.25 0.5 1 RG q 0 G BT ET Q 2 w 4 6 m 12 6 l S",false,false},
    {"0.5 g 4 5 8 2 re f","BT ET 0.5 G 2 w 4 6 m 12 6 l S",false,false},
    {"",
     "0 G 0 0 0 RG 0 0 0 1 K",false,true},
    {"1 0 0 rg 4 4 8 6 re f",
     "0.25 G 0 1 0 RG 0 0 0 1 K 1 0 0 rg 4 4 8 6 re f",false,false},
    {"0.5 g 4 4 8 6 re f",
     "0.1 G 1 0.5 0.25 RG 0.2 0.3 0.4 0.5 K 0.5 g 4 4 8 6 re f",false,false},
    {"q 1 0 0 rg 4 4 8 6 re f Q 0 0 1 rg 12 10 7 5 re f",
     "q 0.1 G 1 1 0 RG 0.1 0.2 0.3 0.4 K 1 0 0 rg 4 4 8 6 re f Q 1 G 0 0.5 1 RG 0 0 1 rg 12 10 7 5 re f",false,false},
    {"q 16 0 0 12 8 3 cm /I Do Q",
     "1 G 0 0 0 RG 0 0 0 0 K q 16 0 0 12 8 3 cm /I Do Q",true,false},
    {"q 16 0 0 12 8 3 cm /I Do Q 1 0 0 rg 4 4 8 6 re f",
     "0 G 1 0 0 RG 0 1 0 0 K q 16 0 0 12 8 3 cm /I Do Q 0.5 G 1 0.5 0 RG 1 0 0 rg 4 4 8 6 re f",true,false},
    {"q 12 6 8 9 re W* n q 16 0 0 12 8 3 cm /I Do Q Q",
     "0.5 G 0 1 1 RG q 12 6 8 9 re W* n 0 0 0 1 K q 16 0 0 12 8 3 cm /I Do Q Q",true,false},
    {"q 12 6 8 9 re W n q 16 0 0 12 8 3 cm /I Do Q Q 0.875 g 24 17 5 3 re f",
     "q 0 G 1 1 1 RG 12 6 8 9 re W n 0 0 0 0 K q 16 0 0 12 8 3 cm /I Do Q Q 1 G 0.875 g 24 17 5 3 re f",true,false},
    {"1 0 0 rg 4 4 8 6 re f q 16 0 0 12 8 3 cm /I Do Q",
     "0 G 1 0 0 RG 0 0 0 1 K 1 0 0 rg 4 4 8 6 re f q 1 G 16 0 0 12 8 3 cm /I Do Q",true,false},
    {"1 0 0 rg 4 4 8 6 re f",
     "1 G 1 0 1 RG 0 1 0 1 K 1 0 0 rg 4 4 8 6 re f",false,false},
    /* Graphics-state settings do not end or repaint the current path. */
    {"4 4 8 6 re f","4 4 8 6 re 0 G f",false,false},
    {"4 4 8 6 re f","4 4 8 6 re 0 0 0 RG f",false,false},
    {"4 4 8 6 re f","4 4 8 6 re 0 0 0 1 K f",false,false}
};

static int positive()
{
    for(const auto& data:cases)
    for(int quarters:{4,5})
    for(int rotation:{0,90})
    for(int dpi:{72,96,144}) {
        std::vector<unsigned char> plain,got;
        CHECK(render(original(data.plain,data.image,quarters,rotation),
                     quarters,rotation,dpi,plain)==EXIT_SUCCESS);
        CHECK(render(original(data.decorated,data.image,quarters,rotation),
                     quarters,rotation,dpi,got)==EXIT_SUCCESS);
        CHECK(plain.size()==got.size() &&
              std::memcmp(plain.data(),got.data(),got.size())==0);
        bool all_white=true,has_ink=false;
        for(size_t k=0;k<got.size();k+=3u) {
            const bool white=got[k]==255u &&
                got[k+1u]==255u && got[k+2u]==255u;
            all_white&=white;has_ink|=!white;
        }
        CHECK(data.blank?all_white:has_ink);
    }
    return EXIT_SUCCESS;
}

static int negative()
{
    const char *const bad[]={
        "G",
        "1 2 G",
        "true G",
        "/Bad G",
        "-0.01 G",
        "1.01 G",
        "RG",
        "0 RG",
        "1 2 RG",
        "0 0 0 0 RG",
        "/Bad 0 0 RG",
        "true 0 0 RG",
        "0 -0.001 0 RG",
        "0 0 1.01 RG",
        "K",
        "0 0 0 K",
        "0 0 0 0 0 K",
        "0 0 true 0 K",
        "0 0 -0.1 0 K",
        "0 0 0 1.01 K",
        "/Bad 0 0 0 K",
        "1 0 0 rg 4 4 8 6 re f 2 G",
        "1 0 0 rg 4 4 8 6 re f 0 2 0 RG",
        "1 0 0 rg 4 4 8 6 re f 0 0 0 2 K",
        "q 12 6 8 9 re W 0 G n Q",
        "0 0 0 1 K 4 4 8 6 re 2 S",
        "0 0 0 RG BT /Span MP ET",
        "0 0 0 1 K 0 1 1 -0.1 k 4 4 8 6 re f",
        "0 1 1 k",
        "1 0 0 rg 4 4 8 6 re f 0 0 1 true k",
        "BT 0 0 1 1.01 k ET",
        "/DeviceCMYK CS 0 1 1 SC",
        "/DeviceCMYK cs BT 0 0 0 2 scn ET",
        "/DeviceRGB CS 0 0 0 1 SCN",
        "/Inks cs 1 0 1 /Bad scn",
        "/Loop CS 4 4 8 6 re S",
        "/Missing cs 4 4 8 6 re f",
        "BT /Pattern CS ET",
        "0 G 0 0 0 1 K /Missing Do",
        "q 16 0 0 12 8 3 cm /I Do Q 2 G",
        "q 12 6 8 9 re W n q 16 0 0 12 8 3 cm /I Do Q Q 0 0 2 RG",
        "0 G Q",
        "0 0 0 1 K /Bad gs",
        "0 0 0 RG /DeviceCMYK 1 cs",
        "0.5 G 0.5 0.5 0.5 RG 0 0 0 0 K /A scn",
        "0 0 0 RG q 4 4 8 6 re f Q 0 0 0 1 K 1 B"
    };
    for(const char *ops:bad)
    for(int dpi:{72,96,144}) {
        const bool with_image=std::strstr(ops,"/I Do")!=nullptr;
        CHECK(write_pdf(original(ops,with_image,4,0)));
        quantapdf_document *doc=nullptr;
        quantapdf_page *page=nullptr;
        quantapdf_bitmap *bitmap=
            reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
        OK(quantapdf_open(filename,nullptr,&doc));
        CHECK(std::remove(filename)==0);
        OK(quantapdf_load_page(doc,0,&page));
        quantapdf_render_options opts{};
        opts.dpi=(float)dpi;
        const auto status=quantapdf_render_page_with_options(
            page,&opts,&bitmap);
        CHECK(status!=QUANTAPDF_OK && bitmap==nullptr);
        quantapdf_drop_page(page);
        quantapdf_close(doc);
    }
    return EXIT_SUCCESS;
}

static int cmyk_opacity()
{
    // Two disjoint, pixel-aligned rectangles with the same CMYK color.
    // The first uses ca=1/4, the second is a line with CA=1/2.
    std::vector<unsigned char> rgba;
    CHECK(render(original("/Half gs 1 .25 0 .25 k 4 4 8 2 re f "
                          "BT 1 .25 0 .25 K ET 2 w 4 9 m 12 9 l S",
                          false,4,0),4,0,72,rgba,true)==EXIT_SUCCESS);
    for(size_t y=0;y<24u;++y)for(size_t x=0;x<32u;++x) {
        const auto *pixel=rgba.data()+4u*(32u*y+x);
        const unsigned alpha=(x<4u || x>=12u)?0u:
            (y>=18u && y<20u)?64u:(y>=14u && y<16u)?128u:0u;
        CHECK(pixel[0]==0u && pixel[1]==(alpha?128u:0u) &&
              pixel[2]==(alpha?191u:0u) && pixel[3]==alpha);
    }
    return EXIT_SUCCESS;
}

int main()
{
    CHECK(positive()==EXIT_SUCCESS);
    CHECK(negative()==EXIT_SUCCESS);
    CHECK(cmyk_opacity()==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

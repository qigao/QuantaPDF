/* Original PDF cubic Bezier c opaque Fill for public Native Source V10.
 * Valid negative widths/heights preserve the author's m/l/l/l/h winding
 * and must paint identically to rectangles with the same area. Original
 * PDF source is authored by QPDF; there is ONE pure C11 raster producer,
 * no PDFium, fallback, IR re-export or second rendering oracle. */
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
    std::fprintf(stderr,"Native cubic Fill failed line %d: %s\n", \
                 __LINE__,#e);return EXIT_FAILURE; \
} } while(0)
#define OK(e) CHECK((e)==QUANTAPDF_OK)

using Obj=QPDFObjectHandle;
static const char *const filename="native-original-cubic-fill.pdf";

static bool write_pdf(const std::string& content)
{
    FILE *f=nullptr;
#ifdef _WIN32
    if(fopen_s(&f,filename,"wb")!=0)return false;
#else
    f=std::fopen(filename,"wb");
#endif
    if(f==nullptr)return false;
    const bool complete=
        std::fwrite(content.data(),1u,content.size(),f)==content.size();
    return std::fclose(f)==0 && complete;
}
static std::string operators(int kind,bool even_odd)
{
    const std::string paint=even_odd?" f*":" f";
    const std::string arch="4 5 m 4 18 20 18 20 5 c "
        "20 4 l 4 4 l h";
    const std::string lens="4 5 m 4 18 20 18 20 5 c "
        "20 2 4 2 4 5 c h";
    const std::string image="q 16 0 0 12 8 3 cm /I Do Q";
    if(kind==0)return "1 0 0 rg "+arch+paint;
    if(kind==1)return "0.5 g "+lens+paint;
    if(kind==2)return "q 0 w 2 J 1 j 3 M [1 2] 0 d "
        "1 G 0 1 0 RG 0 0 0 1 K 1 0 0 rg "+
        arch+paint+" Q";
    if(kind==3)return "1 0 0 rg "+arch+paint+
        " 0 0 1 rg 24 17 5 3 re f";
    if(kind==4)return image+" 1 0 0 rg "+arch+paint;
    if(kind==5)return "1 0 0 rg "+arch+paint+" "+image;
    if(kind==6)return "4 5 m 4 18 20 18 20 5 c "
        "20 4 l 4 4 l h n 1 0 0 rg "+arch+paint;
    if(kind==7)return "q 1 0 0 1 2 1 cm 1 0 0 rg "+
        arch+paint+" Q";
    if(kind==8)return "1 0 0 rg 4 5 m "
        "4 15 8 17 12 17 c "
        "16 17 20 15 20 5 c "
        "20 4 l 4 4 l h"+paint;
    return {};
}

static std::string original(const std::string& contents,
                            bool with_image,int quarter_unit,int rotation)
{
    auto pdf=QPDF::create();
    pdf->emptyPDF();
    auto pages=pdf->getRoot().getKey("/Pages");
    auto page=pdf->makeIndirectObject(
        Obj::parse("<< /Type /Page /MediaBox [0 0 32 24] >>"));
    page.replaceKey("/Parent",pages);
    page.replaceKey("/UserUnit",Obj::parse(
        std::to_string((double)quarter_unit/4.0)));
    page.replaceKey("/Rotate",Obj::newInteger(rotation));
    pages.replaceKey("/Kids",Obj::newArray({page}));
    pages.replaceKey("/Count",Obj::newInteger(1));
    page.replaceKey("/Contents",pdf->newStream(contents));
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
        auto xobjects=Obj::newDictionary();
        xobjects.replaceKey("/I",image);
        auto resources=Obj::newDictionary();
        resources.replaceKey("/XObject",xobjects);
        page.replaceKey("/Resources",resources);
    }
    QPDFWriter writer(*pdf);
    writer.setOutputMemory();
    writer.write();
    const auto blob=writer.getBufferSharedPointer();
    return std::string(reinterpret_cast<const char*>(blob->getBuffer()),
                       blob->getSize());
}
static int rendered_rgb(const std::string& pdf,int quarters,int angle,int dpi,
                        std::vector<unsigned char>& rgb)
{
    CHECK(write_pdf(pdf));
    quantapdf_context *context=nullptr;
    quantapdf_document *doc=nullptr;
    quantapdf_page *page=nullptr;
    quantapdf_bitmap *bitmap=nullptr;
    OK(quantapdf_context_create(&context));
    OK(quantapdf_open_with_context(context,filename,nullptr,&doc));
    CHECK(std::remove(filename)==0);
    OK(quantapdf_load_page(doc,0,&page));
    quantapdf_render_options options{};
    options.dpi=(float)dpi;
    const auto status=quantapdf_render_page_with_options(
        page,&options,&bitmap);
    if(status!=QUANTAPDF_OK)
        std::fprintf(stderr,"cubic Fill rejected quarters=%d "
            "original_rotate=%d dpi=%d status=%d\n",
            quarters,angle,dpi,(int)status);
    CHECK(status==QUANTAPDF_OK && bitmap!=nullptr);
    int width=0,height=0,stride=0,channels=0;
    const unsigned char *pixels=nullptr;
    size_t bytes=0u;
    OK(quantapdf_bitmap_dimensions(
        bitmap,&width,&height,&stride,&channels));
    OK(quantapdf_bitmap_data(bitmap,&pixels,&bytes));
    const int source_w=(angle==90||angle==270)?24:32;
    const int source_h=(angle==90||angle==270)?32:24;
    const int expected_w=(source_w*quarters*dpi+287)/288;
    const int expected_h=(source_h*quarters*dpi+287)/288;
    CHECK(width==expected_w && height==expected_h &&
          stride==width*3 && channels==3 &&
          bytes==(size_t)stride*(size_t)height && pixels!=nullptr);
    rgb.assign(pixels,pixels+bytes);
    quantapdf_drop_page(page);
    quantapdf_close(doc);
    quantapdf_drop_context(context);
    /* The detached Context-owned public Bitmap is still live after
     * all source/owner handles and original file have retired. */
    const unsigned char *retained=nullptr;
    size_t retained_bytes=0u;
    OK(quantapdf_bitmap_data(bitmap,&retained,&retained_bytes));
    CHECK(retained!=nullptr && retained_bytes==rgb.size() &&
          std::memcmp(rgb.data(),retained,retained_bytes)==0);
    quantapdf_drop_bitmap(bitmap);
    return EXIT_SUCCESS;
}
static int positive(void)
{
    for(int kind=0;kind<=8;++kind)
    for(int quarters:{4,5})
    for(int angle:{0,90})
    for(int dpi:{72,96,144}) {
        const bool with_image=(kind==4 || kind==5);
        const auto even=original(operators(kind,true),
                                 with_image,quarters,angle);
        const auto nonzero=original(operators(kind,false),
                                    with_image,quarters,angle);
        std::vector<unsigned char> reference,got;
        CHECK(rendered_rgb(nonzero,quarters,angle,dpi,reference)
              ==EXIT_SUCCESS);
        CHECK(rendered_rgb(even,quarters,angle,dpi,got)
              ==EXIT_SUCCESS);
        CHECK(reference.size()==got.size() &&
              std::memcmp(reference.data(),got.data(),got.size())==0);
        bool has_ink=false,has_white=false;
        for(size_t i=0u;i<got.size();i+=3u) {
            const bool white=got[i]==255u &&
                got[i+1u]==255u && got[i+2u]==255u;
            has_ink|=!white;has_white|=white;
        }
        CHECK(has_ink && has_white);
        /* Actual curved interior versus exterior, not merely any
         * generic nonblank rectangle. Source is 32x24 at 72 DPI. */
        if(kind==0 && quarters==4 && angle==0 && dpi==72) {
            const size_t center=(13u*32u+12u)*3u;
            const size_t above=(3u*32u+12u)*3u;
            CHECK(reference[center]==255u &&
                  reference[center+1u]==0u &&
                  reference[center+2u]==0u);
            CHECK(reference[above]==255u &&
                  reference[above+1u]==255u &&
                  reference[above+2u]==255u);
        }
    }
    return EXIT_SUCCESS;
}

/* Current-path points survive q/Q and each segment freezes its actual CTM.
 * The green inner state is restored before red paint, independently of
 * whether the path was closed before the save. */
static int path_scope_positive()
{
    const std::string base="1 0 0 rg 4 5 m 4 18 20 18 20 5 c 20 4 l 4 4 l h";
    const std::string transformed="1 0 0 rg 4 5 m q 1 0 0 1 0 1 cm 0 1 0 rg "
        "4 17 20 17 20 4 c Q 20 4 l 4 4 l h f";
    for(int quarters:{4,5})for(int rotation:{0,90})for(int dpi:{72,96,144}) {
        std::vector<unsigned char> reference,closed,saved;
        CHECK(rendered_rgb(original(base+" f",false,quarters,rotation),quarters,rotation,dpi,reference)==EXIT_SUCCESS);
        CHECK(rendered_rgb(original(base+" q f Q",false,quarters,rotation),quarters,rotation,dpi,closed)==EXIT_SUCCESS);
        CHECK(rendered_rgb(original(transformed,false,quarters,rotation),quarters,rotation,dpi,saved)==EXIT_SUCCESS);
        CHECK(reference==closed && reference==saved);
        std::vector<unsigned char> unobserved_clip;
        CHECK(rendered_rgb(original(base+" f 4 5 m 4 18 20 18 20 5 c 20 4 l 4 4 l h W n",false,quarters,rotation),quarters,rotation,dpi,unobserved_clip)==EXIT_SUCCESS);
        CHECK(reference==unobserved_clip);
    }
    return EXIT_SUCCESS;
}

static int unpainted_clip()
{
    for(const char *rule:{"W","W*"})for(int dpi:{72,96,144}) {
        std::vector<unsigned char> pixels;
        CHECK(rendered_rgb(original(std::string("q 4 5 m 4 18 20 18 20 5 c 20 4 l 4 4 l h ")+rule+" n Q",false,4,0),4,0,dpi,pixels)==EXIT_SUCCESS);
        for(unsigned char value:pixels)CHECK(value==255u);
    }
    return EXIT_SUCCESS;
}

static int fractional_curves()
{
    const char *const paths[][2]={
        {"4 5 m 4.125 18 20 18 20 5 c 20 4 l 4 4 l h",
         "q 1 0 0 1 1 0 cm 3 5 m 3.125 18 19 18 19 5 c 19 4 l 3 4 l h"},
        {"4 5 m 20.125 18 20 5 v 20 4 l 4 4 l h",
         "q 1 0 0 1 1 0 cm 3 5 m 19.125 18 19 5 v 19 4 l 3 4 l h"},
        {"4 5 m 4.125 18 20 5 y 20 4 l 4 4 l h",
         "q 1 0 0 1 1 0 cm 3 5 m 3.125 18 19 5 y 19 4 l 3 4 l h"}
    };
    for(const auto& path:paths)for(bool even:{false,true})for(int quarters:{4,5})
    for(int rotation:{0,90})for(int dpi:{72,96,144}) {
        const std::string paint=even?" f*":" f";
        std::vector<unsigned char> actual,reference;
        CHECK(rendered_rgb(original(path[0]+paint,false,quarters,rotation),quarters,rotation,dpi,actual)==EXIT_SUCCESS);
        CHECK(rendered_rgb(original(path[1]+paint+" Q",false,quarters,rotation),quarters,rotation,dpi,reference)==EXIT_SUCCESS);
        CHECK(actual==reference);
    }
    return EXIT_SUCCESS;
}

static int stroke_curves()
{
    const std::string curve="4 5 m 4 18 20 18 20 5 c 20 4 l 4 4 l h ";
    const std::string red="1 0 0 rg ";
    const std::pair<std::string,std::string> paths[]={
        {red+curve+"B",red+curve+"f "+curve+"S"},
        {"4 5 m 4 5 20 18 20 5 c S","BT ET 4 5 m 20 18 20 5 v S"},
        {"4 5 m 4 18 20 5 20 5 c S","4 5 m 4 18 20 5 y S"},
        {"4 5 m 4 18 20 18 20 5 c S","20 5 m 20 18 4 18 4 5 c S"}
    };
    for(const auto& pair:paths)for(int dpi:{72,96}) {
        std::vector<unsigned char> actual,reference;
        CHECK(rendered_rgb(original(pair.first,false,4,0),4,0,dpi,actual)==EXIT_SUCCESS);
        CHECK(rendered_rgb(original(pair.second,false,4,0),4,0,dpi,reference)==EXIT_SUCCESS);
        CHECK(actual==reference);
        bool ink=false;
        for(unsigned char channel:actual)ink|=channel!=255u;
        CHECK(ink);
    }
    return EXIT_SUCCESS;
}

/* This cubic has derivative 12(1-t^2,2t) and arc length 12t+4t^3.
 * The independently authored solid pieces below cut it at t=1/4,1/2,3/4.
 * The scaled example also forces a non-dyadic cut at t=1/3. */
static int dashed_curves()
{
    const std::string whole="2 4 m 6 4 10 8 10 16 c ";
    const std::string left="2 4 m 4 4 6 5 7.5 7 c ";
    const std::string right="7.5 7 m 9 9 10 12 10 16 c ";
    const std::string pen="1.5 .25 0 1 1 1 cm 1.25 w 2 J ";
    const std::pair<std::string,std::string> paths[]={
        {"[6.5 30] 0 d "+whole+"S",left+"S"},
        {"1 J [9.5 6.5] 9.5 d "+whole+"S","1 J "+right+"S"},
        {pen+"[6.5 30] 0 d "+whole+"S",pen+left+"S"},
        {"2 J [3.0625 7.625 5.3125 30] 0 d "+whole+"S",
         "2 J 2 4 m 3 4 4 4.25 4.9375 4.75 c 9.3125 10.75 m 9.75 12.25 10 14 10 16 c S"},
        {"[3.5 20] 0 d 2 4 m 5.375 4 8.75 7.375 8.75 14.125 c S",
         "2 4 m 3.125 4 4.25 4.375 5.25 5.125 c S"},
        /* This v curve has s(t)=8((1+t^2)^(3/2)-1), s(3/4)=7.625.
         * Reverse the solid reference to exercise both repeated controls. */
        {"2 J [7.625 30] 0 d 2 4 m 6 4 14 12 v S",
         "2 J 8.75 7.375 m 4.25 4 2 4 y S"},
        {"0 w [6.5 30] 0 d "+whole+"14 4 m 18 4 22 8 22 16 c S",
         "0 w "+left+"14 4 m 16 4 18 5 19.5 7 c S"},
        {pen+"0 w [6.5 30] 0 d "+whole+"S",pen+"0 w "+left+"S"},
        {pen+"0 w [30] 0 d "+whole+"S",pen+"0 w "+whole+"S"},
        {"-1 .25 0 1 22 0 cm 0 w 1 J 1 j [18 30] 0 d "+whole+"18 16 l S",
         "-1 .25 0 1 22 0 cm 0 w 1 J 1 j "+whole+"12 16 l S"},
        {"2 0 0 1 0 0 cm 0 w 2 J [0 30] 0 d "+whole+"S",
         "0 w 2 J [0 30] 0 d 4 4 m 6 4 l S"},
        {"[8.5 20] 0 d 2 2 m 2 4 l 6 4 10 8 10 16 c S",
         "2 2 m 2 4 l 4 4 6 5 7.5 7 c S"},
        {"[18 20] 0 d "+whole+"18 16 l S",whole+"12 16 l S"},
        {"2 J [16 20] 0 d "+whole+"18 16 l S","2 J "+whole+"S"},
        {"1 J [0 16] 0 d "+whole+"S","1 J [0 16] 0 d 2 4 m 3 4 l S"},
        {"[27 20] 0 d "+whole+"2 16 l s",whole+"2 16 l 2 13 l S"},
        {"2 J [0 16] 9.5 d "+whole+"S","2 J [0 16] 0 d 7.5 7 m 10.5 11 l S"},
        {"[1] 0 d 4 5 m 4 18 20 18 20 5 c S",
         "[1 1] 2 d 4 5 m 4 11.5 8 14.75 12 14.75 c 16 14.75 20 11.5 20 5 c S"}
    };
    for(const auto& pair:paths)for(int dpi:{72,96}) {
        const int quarters=dpi==72?4:5,rotation=dpi==72?0:90;
        std::vector<unsigned char> actual,reference;
        if(rendered_rgb(original(pair.first,false,quarters,rotation),quarters,rotation,dpi,actual)!=EXIT_SUCCESS ||
           rendered_rgb(original(pair.second,false,quarters,rotation),quarters,rotation,dpi,reference)!=EXIT_SUCCESS ||
           actual!=reference) {
            std::fprintf(stderr,"Dashed curve comparison failed at %d dpi\n%s\n%s\n",
                         dpi,pair.first.c_str(),pair.second.c_str());
            return EXIT_FAILURE;
        }
        bool ink=false;
        for(unsigned char channel:actual)ink|=channel!=255u;
        CHECK(ink);
    }
    return EXIT_SUCCESS;
}

static int negative(void)
{
    const char *const invalid[]={
        "[.001] 0 d 4 5 m 4 18 20 18 20 5 c S",
        "4 5 m 4 18 20 18 20 5 c 20 4 l 4 4 l h 1 B",
        "4 18 20 18 20 5 c 20 4 l 4 4 l h f",
        "4 5 m c",
        "4 5 m 4 18 20 18 20 c 20 4 l 4 4 l h f",
        "4 5 m true 18 20 18 20 5 c 20 4 l 4 4 l h f",
        "4 5 m 4 18 20 18 20 5 0 c 20 4 l 4 4 l h f",
        "4 5 m 4 18 20 18 20 5 v 20 4 l 4 4 l h f",
        "4 5 m 4 18 20 18 20 5 y 20 4 l 4 4 l h f",
        "1 0 0 rg 4 5 m 4 18 20 18 20 5 c 20 4 l 4 4 l h f BT /Span MP ET",
        "1 0 0 rg 4 5 m 4 18 20 18 20 5 c 20 4 l 4 4 l h f 4 5 m 4 18 20 18 20 5 c 1 S",
        "q 16 0 0 12 8 3 cm /I Do Q 4 5 m 4 18 20 18 20 5 c 20 4 l 4 4 l h f Q",
        "q 16 0 0 12 8 3 cm /Missing Do Q 1 0 0 rg 4 5 m 4 18 20 18 20 5 c 20 4 l 4 4 l h f"
    };
    for(const char *content:invalid)
    for(int dpi:{72,96,144}) {
        const bool with_image=
            std::strstr(content,"/I Do")!=nullptr ||
            std::strstr(content,"/Missing Do")!=nullptr;
        CHECK(write_pdf(original(content,with_image,4,0)));
        quantapdf_document *doc=nullptr;
        quantapdf_page *page=nullptr;
        quantapdf_bitmap *bitmap=
            reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
        OK(quantapdf_open(filename,nullptr,&doc));
        CHECK(std::remove(filename)==0);
        OK(quantapdf_load_page(doc,0,&page));
        quantapdf_render_options options{};
        options.dpi=(float)dpi;
        const auto status=quantapdf_render_page_with_options(
            page,&options,&bitmap);
        CHECK(status!=QUANTAPDF_OK && bitmap==nullptr);
        quantapdf_drop_page(page);
        quantapdf_close(doc);
    }
    return EXIT_SUCCESS;
}

/* v: first cubic control equals the authored current point.
 * y: second cubic control equals the authored endpoint. Source
 * already owns the current endpoint even when the predecessor is c.
 * Compare complete RGB of two independently QPDF-authored originals,
 * without a second raster provider or IR re-export. */
static int shorthand_positive(void)
{
    struct pair {
        const char *explicit_c;
        const char *short_c;
        bool image;
    };
    const pair shapes[]={
        {"1 0 0 rg 4 5 m 4 5 20 18 20 5 c 20 4 l 4 4 l h",
         "1 0 0 rg 4 5 m 20 18 20 5 v 20 4 l 4 4 l h",false},
        {"1 0 0 rg 4 5 m 4 18 20 5 20 5 c 20 4 l 4 4 l h",
         "1 0 0 rg 4 5 m 4 18 20 5 y 20 4 l 4 4 l h",false},
        {"1 0 0 rg 4 5 m 4 15 12 17 12 5 c "
         "12 5 20 17 20 5 c 20 4 l 4 4 l h",
         "1 0 0 rg 4 5 m 4 15 12 17 12 5 c "
         "20 17 20 5 v 20 4 l 4 4 l h",false},
        {"1 0 0 rg 4 5 m 4 15 12 17 12 5 c "
         "14 14 20 5 20 5 c 20 4 l 4 4 l h",
         "1 0 0 rg 4 5 m 4 15 12 17 12 5 c "
         "14 14 20 5 y 20 4 l 4 4 l h",false},
        {"q 16 0 0 12 8 3 cm /I Do Q "
         "1 0 0 rg 4 5 m 4 5 20 18 20 5 c 20 4 l 4 4 l h",
         "q 16 0 0 12 8 3 cm /I Do Q "
         "1 0 0 rg 4 5 m 20 18 20 5 v 20 4 l 4 4 l h",true},
        {"q 1 w 2 J 0 j 3 M [1 2] 0 d 0 G 1 0 1 RG "
         "0 0 0 1 K Q 1 0 0 rg 4 5 m "
         "4 18 20 5 20 5 c 20 4 l 4 4 l h",
         "q 1 w 2 J 0 j 3 M [1 2] 0 d 0 G 1 0 1 RG "
         "0 0 0 1 K Q 1 0 0 rg 4 5 m "
         "4 18 20 5 y 20 4 l 4 4 l h",false}
    };
    for(const auto& item:shapes)
    for(bool even_odd:{false,true})
    for(int quarters:{4,5})
    for(int rotation:{0,90})
    for(int dpi:{72,96,144}) {
        const std::string paint=even_odd?" f*":" f";
        const auto expanded=original(
            std::string(item.explicit_c)+paint,item.image,
            quarters,rotation);
        const auto abbreviated=original(
            std::string(item.short_c)+paint,item.image,
            quarters,rotation);
        std::vector<unsigned char> reference,got;
        CHECK(rendered_rgb(expanded,quarters,rotation,dpi,reference)
              ==EXIT_SUCCESS);
        CHECK(rendered_rgb(abbreviated,quarters,rotation,dpi,got)
              ==EXIT_SUCCESS);
        CHECK(reference.size()==got.size() &&
              std::memcmp(reference.data(),got.data(),got.size())==0);
        bool ink=false,white=false;
        for(size_t i=0u;i<got.size();i+=3u) {
            const bool blank=got[i]==255u &&
                got[i+1u]==255u && got[i+2u]==255u;
            ink|=!blank;white|=blank;
        }
        CHECK(ink && white);
    }
    return EXIT_SUCCESS;
}

/* Out-of-viewport controls keep their original geometry. Compare an
 * independently authored translated construction, and an explicit MOVE
 * with h's current-point continuation, over every retained page transform.
 * These are complete geometric equivalences, not analytic curve goldens. */
static int viewport_and_close_positive()
{
    struct pair { const char *reference; const char *continued; };
    const pair shapes[]={
        {"q 1 0 0 1 0 -1 cm 4 6 m 4 0 20 19 20 6 c 20 5 l 4 5 l h",
         "4 5 m 4 -1 20 18 20 5 c 20 4 l 4 4 l h"},
        {"q 1 0 0 1 0 -1 cm 4 6 m 4 0 20 6 y 20 5 l 4 5 l h",
         "4 5 m 4 -1 20 5 y 20 4 l 4 4 l h"}
    };
    for(const auto& item:shapes)
    for(bool even:{false,true})for(int quarters:{4,5})
    for(int rotation:{0,90})for(int dpi:{72,96,144}) {
        const std::string paint=even?" f*":" f";
        std::vector<unsigned char> reference,got;
        CHECK(rendered_rgb(original(std::string(item.reference)+paint+" Q",false,quarters,rotation),quarters,rotation,dpi,reference)==EXIT_SUCCESS);
        CHECK(rendered_rgb(original(std::string(item.continued)+paint,false,quarters,rotation),quarters,rotation,dpi,got)==EXIT_SUCCESS);
        CHECK(reference==got);
        bool ink=false,white=false;
        for(unsigned char value:got){ink|=value!=255u;white|=value==255u;}
        CHECK(ink && white);
    }
    const std::string prefix="4 5 m 4 18 20 18 20 5 c 20 4 l 4 4 l h ";
    for(const char *segment:{"4 18 20 18 20 5 c","20 18 20 5 v","4 18 20 5 y"})
    for(bool even:{false,true})for(int quarters:{4,5})
    for(int rotation:{0,90})for(int dpi:{72,96,144}) {
        const std::string paint=even?" f*":" f";
        std::vector<unsigned char> reference,got;
        CHECK(rendered_rgb(original(prefix+"4 5 m "+segment+paint,false,quarters,rotation),quarters,rotation,dpi,reference)==EXIT_SUCCESS);
        CHECK(rendered_rgb(original(prefix+segment+paint,false,quarters,rotation),quarters,rotation,dpi,got)==EXIT_SUCCESS);
        CHECK(reference==got);
    }
    for(bool even:{false,true})for(int quarters:{4,5})
    for(int rotation:{0,90})for(int dpi:{72,96,144}) {
        const std::string content=std::string("-4 5 m -4 -1 -20 18 -20 5 c -20 4 l -4 4 l h")+(even?" f*":" f");
        std::vector<unsigned char> got;
        CHECK(rendered_rgb(original(content,false,quarters,rotation),quarters,rotation,dpi,got)==EXIT_SUCCESS);
        for(unsigned char value:got)CHECK(value==255u);
    }
    return EXIT_SUCCESS;
}

static int shorthand_negative(void)
{
    const char *const bad[]={
        "20 18 20 5 v 20 4 l 4 4 l h f",
        "4 18 20 5 y 20 4 l 4 4 l h f",
        "4 5 m v",
        "4 5 m 20 18 20 v 20 4 l 4 4 l h f",
        "4 5 m 4 18 20 5 0 y 20 4 l 4 4 l h f",
        "4 5 m /Bad 18 20 5 v 20 4 l 4 4 l h f",
        "4 5 m 20 18 20 5 v 20 4 l 4 4 l h 1 S",
        "4 5 m 4 18 20 5 y 20 4 l 4 4 l h 1 B",
        "1 0 0 rg 4 5 m 20 18 20 5 v 20 4 l 4 4 l h f "
        "4 5 m 4 18 20 5 y 1 S",
        "q 16 0 0 12 8 3 cm /I Do Q 1 0 0 rg "
        "4 5 m 20 18 20 5 v 20 4 l 4 4 l h f BT /Span MP ET"
    };
    for(const char *content:bad)
    for(int dpi:{72,96,144}) {
        const bool has_image=std::strstr(content,"/I Do")!=nullptr;
        CHECK(write_pdf(original(content,has_image,4,0)));
        quantapdf_document *doc=nullptr;
        quantapdf_page *page=nullptr;
        quantapdf_bitmap *bitmap=
            reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
        OK(quantapdf_open(filename,nullptr,&doc));
        CHECK(std::remove(filename)==0);
        OK(quantapdf_load_page(doc,0,&page));
        quantapdf_render_options options{};
        options.dpi=(float)dpi;
        const auto status=quantapdf_render_page_with_options(
            page,&options,&bitmap);
        CHECK(status!=QUANTAPDF_OK && bitmap==nullptr);
        quantapdf_drop_page(page);
        quantapdf_close(doc);
    }
    return EXIT_SUCCESS;
}

int main()
{
    CHECK(positive()==EXIT_SUCCESS);
    CHECK(path_scope_positive()==EXIT_SUCCESS);
    CHECK(unpainted_clip()==EXIT_SUCCESS);
    CHECK(fractional_curves()==EXIT_SUCCESS);
    CHECK(stroke_curves()==EXIT_SUCCESS);
    CHECK(dashed_curves()==EXIT_SUCCESS);
    CHECK(negative()==EXIT_SUCCESS);
    CHECK(shorthand_positive()==EXIT_SUCCESS);
    CHECK(viewport_and_close_positive()==EXIT_SUCCESS);
    CHECK(shorthand_negative()==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

#include <quantapdf/quantapdf.h>
#include "native_form_fixture.h"
#include "native_image_depth_fixture.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>

#define CHECK(e) do { if(!(e)) { \
    std::fprintf(stderr,"Inline image failed at %d: %s\n",__LINE__,#e); \
    return EXIT_FAILURE; \
} } while(0)
#define OK(e) CHECK((e)==QUANTAPDF_OK)

bool write_pdf(const std::string& filename,const std::string& content);

namespace {
using namespace native_form_fixture;
using bytes=std::vector<unsigned char>;
const std::string placement="q 8 0 0 4 2 2 cm ";

int with_page(const std::string& filename,const std::string& content,auto inspect)
{
    CHECK(write_pdf(filename,content));
    quantapdf_document *document=nullptr;
    quantapdf_page *page=nullptr;
    OK(quantapdf_open(filename.c_str(),nullptr,&document));
    CHECK(std::remove(filename.c_str())==0);
    OK(quantapdf_load_page(document,0,&page));
    quantapdf_close(document);
    const int status=inspect(page);
    quantapdf_drop_page(page);
    return status;
}

// The page has an 8 x 4 pt image on a transparent 12 x 8 pt canvas.
int check_paint(const std::string& filename,const std::string& pdf,int width,int height,
                const bytes& samples,bool stencil=false)
{
    const size_t channels=stencil?4u:3u;
    CHECK(samples.size()==channels*size_t(width)*size_t(height));
    quantapdf_image_page *snapshot=nullptr;
    const int checked=with_page(filename,pdf,[&](quantapdf_page *page) {
        for(int scale:{1,2}) {
            const quantapdf_render_options options{float(72*scale),0,0,{},1};
            quantapdf_bitmap *raw=nullptr;
            const auto render=quantapdf_render_page_with_options(page,&options,&raw);
            if(render!=QUANTAPDF_OK)std::fprintf(stderr,"Inline at %d dpi returned %d\n",72*scale,int(render));
            CHECK(render==QUANTAPDF_OK);
            std::unique_ptr<quantapdf_bitmap,decltype(&quantapdf_drop_bitmap)> bitmap(raw,quantapdf_drop_bitmap);
            const unsigned char *pixels=nullptr;
            size_t size=0;
            OK(quantapdf_bitmap_data(raw,&pixels,&size));
            CHECK(size==size_t(12*8*scale*scale*4));
            for(int y=0;y<8*scale;++y)for(int x=0;x<12*scale;++x) {
                std::array<unsigned char,4> expected{};
                if(x>=2*scale && x<10*scale && y>=2*scale && y<6*scale) {
                    const int col=(x-2*scale)*width/(8*scale),row=(y-2*scale)*height/(4*scale);
                    const size_t pos=channels*size_t(row*width+col);
                    expected[3]=255;
                    std::copy_n(samples.data()+pos,channels,expected.data());
                }
                CHECK(std::memcmp(pixels+4*(y*12*scale+x),expected.data(),4)==0);
            }
        }
        OK(quantapdf_extract_images(page,&snapshot));
        CHECK(snapshot);
        return EXIT_SUCCESS;
    });
    CHECK(checked==EXIT_SUCCESS);
    size_t count=0;
    OK(quantapdf_image_count(snapshot,&count));
    CHECK(count==1);
    quantapdf_image_info info{};
    info.struct_size=sizeof(info);
    OK(quantapdf_image_get_info(snapshot,0,&info));
    CHECK(info.pixel_width==width && info.pixel_height==height);
    if(stencil)CHECK(info.bits_per_component==1 && info.components==1 && info.has_alpha);
    CHECK(info.quad.ul.x==2 && info.quad.ul.y==2 && info.quad.lr.x==10 && info.quad.lr.y==6);
    quantapdf_bitmap *image=nullptr;
    OK(quantapdf_image_render(snapshot,0,&image));
    quantapdf_drop_image_page(snapshot);
    const unsigned char *pixels=nullptr;
    size_t size=0;
    OK(quantapdf_bitmap_data(image,&pixels,&size));
    CHECK(size==samples.size() && std::memcmp(pixels,samples.data(),size)==0);
    quantapdf_drop_bitmap(image);
    return EXIT_SUCCESS;
}

int indirect_palette(const std::string& filename,const bytes& palette)
{
    const auto original=simple(placement+"BI /W 2 /H 1 /CS /Alias /BPC 1 ID @ EI Q","");
    auto pdf=QPDF::create();
    pdf->processMemoryFile("indirect palette",original.data(),original.size());
    auto spaces=Object::parse("<< /Alias /Table >>");
    auto table=Object::parse("[/Indexed /DeviceRGB 1 null]");
    table.setArrayItem(3,pdf->newStream(std::string(palette.begin(),palette.end())));
    spaces.replaceKey("/Table",pdf->makeIndirectObject(table));
    pdf->getAllPages().front().getKey("/Resources").replaceKey("/ColorSpace",spaces);
    return check_paint(filename,write(*pdf),2,1,palette);
}

int clipped_pair(const std::string& filename,const std::string& rows)
{
    // The first inline image hands off an active clip, opacity and q frame.
    // The same interpolated image painted with Do after Q must match it.
    const std::string paint="2 1 6 2 re W n /Half gs 8 0 0 4 2 0 cm ";
    const auto original=simple("q "+paint+"BI /W 2 /H 2 /BPC 8 /CS /RGB /I true ID "+rows+
        " EI Q BT ET q 1 0 0 1 0 4 cm "+paint+"/Photo Do Q","");
    auto pdf=QPDF::create();
    pdf->processMemoryFile("clipped inline pair",original.data(),original.size());
    auto photo=stream(*pdf,rows,"<< /Subtype /Image /ColorSpace /DeviceRGB /BitsPerComponent 8 "
        "/Width 2 /Height 2 /Interpolate true >>");
    pdf->getAllPages().front().getKey("/Resources").getKey("/XObject").replaceKey("/Photo",photo);
    return with_page(filename,write(*pdf),[](quantapdf_page *page) {
        const quantapdf_render_options options{72,0,0,{},1};
        quantapdf_bitmap *bitmap=nullptr;
        OK(quantapdf_render_page_with_options(page,&options,&bitmap));
        const unsigned char *pixels=nullptr;
        size_t size=0;
        OK(quantapdf_bitmap_data(bitmap,&pixels,&size));
        CHECK(size==12u*8u*4u && std::memcmp(pixels,pixels+size/2u,size/2u)==0);
        for(int y=0;y<4;++y)for(int x=0;x<12;++x)
            CHECK(pixels[(12*y+x)*4+3]==((x>=2 && x<8 && y>=1 && y<3)?128:0));
        quantapdf_drop_bitmap(bitmap);
        quantapdf_image_page *images=nullptr;
        OK(quantapdf_extract_images(page,&images));
        size_t count=0;
        OK(quantapdf_image_count(images,&count));
        CHECK(count==2);
        for(size_t i=0;i<count;++i) {
            quantapdf_image_info info{};
            info.struct_size=sizeof(info);
            OK(quantapdf_image_get_info(images,i,&info));
            CHECK(info.has_alpha && info.quad.ul.y==(i==0?4:0));
        }
        quantapdf_drop_image_page(images);
        return EXIT_SUCCESS;
    });
}

int stencil_occurrences(const std::string& filename)
{
    auto pdf=QPDF::create();
    const auto original=simple("","");
    pdf->processMemoryFile("stencil occurrences",original.data(),original.size());
    auto page=pdf->getAllPages().front();
    auto resources=page.getKey("/Resources");
    auto mark=stream(*pdf,"@","<< /Subtype /Image /Width 2 /Height 1 /ImageMask true >>");
    auto form=stream(*pdf,"BT /Ink cs 1 .25 0 .25 scn ET /Mark Do",
        "<< /Subtype /Form /BBox [0 0 1 1] /Resources << /XObject << >> /ColorSpace << /Ink /DeviceCMYK >> >> >>");
    form.getDict().getKey("/Resources").getKey("/XObject").replaceKey("/Mark",mark);
    resources.getKey("/XObject").replaceKey("/Mark",mark);
    resources.getKey("/XObject").replaceKey("/Tile",form);
    resources.replaceKey("/ColorSpace",Object::parse("<< /Ink /DeviceGray >>"));
    const auto observe=[&](const std::string& content,quantapdf_status expected,const std::vector<bytes>& samples) {
        page.replaceKey("/Contents",pdf->newStream(content));
        quantapdf_image_page *images=nullptr;
        const int checked=with_page(filename,write(*pdf),[&](quantapdf_page *p) {
            CHECK(quantapdf_extract_images(p,&images)==expected);
            CHECK((images!=nullptr)==(expected==QUANTAPDF_OK));
            return EXIT_SUCCESS;
        });
        CHECK(checked==EXIT_SUCCESS);
        if(!images)return EXIT_SUCCESS;
        size_t count=0;
        OK(quantapdf_image_count(images,&count));
        CHECK(count==samples.size());
        for(size_t i=0;i<count;++i) {
            quantapdf_bitmap *bitmap=nullptr;
            OK(quantapdf_image_render(images,i,&bitmap));
            const unsigned char *pixels=nullptr;
            size_t size=0;
            OK(quantapdf_bitmap_data(bitmap,&pixels,&size));
            CHECK(size==samples[i].size() && std::memcmp(pixels,samples[i].data(),size)==0);
            quantapdf_drop_bitmap(bitmap);
        }
        quantapdf_drop_image_page(images);
        return EXIT_SUCCESS;
    };
    const std::string solid="BI /W 2 /H 1 /IM true ID "+std::string(1,'\0')+" EI";
    CHECK(observe("/Mark Do 1 0 0 rg q /Half gs /Ink cs .5 sc /Mark Do Q /Tile Do /Mark Do "+solid,
        QUANTAPDF_OK,{{0,0,0,255,0,0,0,0},{64,64,64,128,0,0,0,0},{0,128,191,255,0,0,0,0},
                      {255,0,0,255,0,0,0,0},{255,0,0,255,0,0}})==EXIT_SUCCESS);
    CHECK(observe("/Pattern cs /P scn BI /W 1 /H 1 /CS /G /BPC 8 ID x EI",
        QUANTAPDF_OK,{{120,120,120}})==EXIT_SUCCESS);
    CHECK(observe("/Mark Do /Pattern cs /P scn /Mark Do",QUANTAPDF_ERROR_UNSUPPORTED,{})==EXIT_SUCCESS);
    CHECK(observe("/Mark Do BI /W 2 /H 1 /IM true /D [1 1] ID x EI",QUANTAPDF_ERROR_FORMAT,{})==EXIT_SUCCESS);
    for(const auto& [name,paint]:std::array<std::pair<const char*,const char*>,3>{{
        {"/DefaultGray","/Mark Do"},{"/DefaultRGB","1 0 0 rg /Mark Do"},{"/DefaultCMYK","0 1 1 0 k /Mark Do"}}}) {
        resources.getKey("/ColorSpace").replaceKey(name,Object::newName("/Other"));
        CHECK(observe(paint,QUANTAPDF_ERROR_UNSUPPORTED,{})==EXIT_SUCCESS);
        resources.getKey("/ColorSpace").removeKey(name);
    }
    return EXIT_SUCCESS;
}

int mixed_text(const std::string& filename,const std::string& paint,const bytes& rgb)
{
    const auto original=native_graphics_fixture::create_alpha_group("","").bytes;
    auto pdf=QPDF::create();
    pdf->processMemoryFile("inline in text",original.data(),original.size());
    auto page=pdf->getAllPages().front();
    page.replaceKey("/MediaBox",Object::parse("[0 0 12 8]"));
    page.getKey("/Resources").replaceKey("/ColorSpace",Object::parse("<< /RGB /DeviceGray >>"));
    page.replaceKey("/Contents",Object::newArray({
        pdf->newStream("BT /F 4 Tf 3 Tr 0 1 Td <002d> Tj ET "+placement+paint),
        pdf->newStream("Q BT 3 1 Td <004a> Tj ET")}));
    const auto content=write(*pdf);
    CHECK(check_paint(filename,content,2,2,rgb)==EXIT_SUCCESS);
    return with_page(filename,content,[](quantapdf_page *p) {
        char *text=nullptr;
        size_t size=0;
        OK(quantapdf_extract_text(p,&text,&size));
        CHECK(std::string(text,size)=="He");
        quantapdf_free(text);
        quantapdf_text_page *structured=nullptr;
        OK(quantapdf_extract_structured_text(p,&structured));
        quantapdf_drop_text_page(structured);
        return EXIT_SUCCESS;
    });
}

int late_rejection(const std::string& filename,const std::string& tail,quantapdf_status expected,
                   bool invalid_syntax=false)
{
    const auto pdf=simple("BI /W 1 /H 1 /CS /G /BPC 8 ID x EI "+tail,"");
    return with_page(filename,pdf,[&](quantapdf_page *page) {
        quantapdf_bitmap *bitmap=reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
        quantapdf_image_page *images=reinterpret_cast<quantapdf_image_page*>(uintptr_t(1));
        const quantapdf_render_options options{72,0,0,{},1};
        const auto render=quantapdf_render_page_with_options(page,&options,&bitmap);
        const auto extract=quantapdf_extract_images(page,&images);
        if(render!=expected || extract!=expected)
            std::fprintf(stderr,"%s returned render=%d extract=%d expected=%d\n",
                tail.c_str(),int(render),int(extract),int(expected));
        CHECK(render==expected && extract==expected && !bitmap && !images);
        if(invalid_syntax) {
            char *text=nullptr;
            size_t size=1;
            CHECK(quantapdf_extract_text(page,&text,&size)==expected && !text && size==0);
        }
        return EXIT_SUCCESS;
    });
}
}

int inline_image_cases(const std::string& filename)
{
    using namespace native_content_fixture;
    const bytes rgb={255,0,0,0,255,0,0,0,255,32,10,13};
    const std::string rows(rgb.begin(),rgb.end());
    const auto placed=[](const std::string& image){return simple(placement+image+" Q","");};
    const std::string raw="BI /W 2 /H 2 /CS /RGB /BPC 8 /I false /Length 1 /Subtype /Form ID "+rows+"\nEI";
    CHECK(check_paint(filename,placed(raw),2,2,rgb)==EXIT_SUCCESS);
    CHECK(clipped_pair(filename,rows)==EXIT_SUCCESS);
    CHECK(mixed_text(filename,raw,rgb)==EXIT_SUCCESS);
    const std::string packed=hex(flate('\0'+rows.substr(0,6)+'\0'+rows.substr(6)));
    const std::string chain="BI /Width 2 /Height 2 /ColorSpace /DeviceRGB /BitsPerComponent 8 "
        "/F [/AHx /Fl] /DP [null << /Predictor 15 /Columns 2 /Colors 3 >>] ID "+packed+" EI";
    CHECK(check_paint(filename,placed(chain),2,2,rgb)==EXIT_SUCCESS);
    CHECK(check_paint(filename,placed("BI /W 2 /H 2 /BPC 8 /CS /RGB /F /RL ID "+
        run_length(rows)+" EI"),2,2,rgb)==EXIT_SUCCESS);
    const bytes palette={255,0,0,0,255,0};
    CHECK(indirect_palette(filename,palette)==EXIT_SUCCESS);
    CHECK(check_paint(filename,placed("BI /W 2 /H 1 /CS [/I /RGB 1 <ff000000ff00>] /BPC 1 ID @ EI"),
        2,1,palette)==EXIT_SUCCESS);
    const auto form=simple(placement+"/Tile Do Q","BI /W 2 /H 1 /CS /Local /BPC 1 ID @ EI",
        "/BBox [0 0 1 1] /Resources << /ColorSpace << /Local [/Indexed /DeviceRGB 1 <ff000000ff00>] >> >>",2u);
    CHECK(check_paint(filename,form,2,1,palette)==EXIT_SUCCESS);
    CHECK(check_paint(filename,placed("1 0 0 rg BI /W 2 /H 1 /IM true /D [1 0] ID \x80 EI"),
        2,1,{255,0,0,255,0,0,0,0},true)==EXIT_SUCCESS);
    CHECK(stencil_occurrences(filename)==EXIT_SUCCESS);
    const auto jpeg=native_image_depth::jpeg_cmyk(false,-1,-1,false);
    bytes color;
    for(size_t i=0;i<64;++i)color.insert(color.end(),{35,23,0});
    CHECK(check_paint(filename,placed("BI /W 8 /H 8 /BPC 8 /CS /CMYK /F [/A85 /DCT] ID "+
        ascii85(jpeg.jpeg)+" EI"),8,8,color)==EXIT_SUCCESS);
    CHECK(check_paint(filename,placed("BI /W 8 /H 8 /BPC 8 /CS /CMYK /Filter /DCTDecode ID "+
        jpeg.jpeg+"\r\nEI"),8,8,color)==EXIT_SUCCESS);
    for(const auto *tail:{"BI /W ID x EI","BI BI","BI /W 1","EI","BI /W 1 /Width 2 ID x EI",
                          "BI /W 1 /H 1 /BPC 8 /CS /G ID x","BT BI /W 1 /H 1 ID x EI ET"})
        CHECK(late_rejection(filename,tail,QUANTAPDF_ERROR_FORMAT,true)==EXIT_SUCCESS);
    for(const auto *tail:{"BI /W 1 /H 1 ID x EI","BI /W 2 /H 1 /BPC 8 /CS /G ID x EI",
                          "BI /W 1 /H 1 /BPC 8 /CS /G ID xx EI",
                          "BI /W 1 /H 1 /BPC 8 /CS /G /F /Fl /DP << /Predictor 12 /Columns 2 >> ID x EI"})
        CHECK(late_rejection(filename,tail,QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    for(const auto *filter:{"/JPXDecode","/JBIG2Decode","/Crypt","/Unknown"})
        CHECK(late_rejection(filename,std::string("BI /W 1 /H 1 /CS /G /BPC 8 /F ")+filter+" ID x EI",
            QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

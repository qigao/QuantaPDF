#include <quantapdf/quantapdf.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "native_form_fixture.h"

#define CHECK(e) do { if(!(e)) { \
    std::fprintf(stderr,"Native Form failed at %d: %s\n",__LINE__,#e); \
    return EXIT_FAILURE; \
} } while(0)
#define OK(e) CHECK((e)==QUANTAPDF_OK)

bool write_pdf(const std::string& filename,const std::string& content);

static int inherited_form_resources(const std::string& filename)
{
    using namespace native_form_fixture;
    const auto bytes=native_graphics_fixture::create_alpha_group("/Outer Do","").bytes;
    auto pdf=QPDF::create();
    pdf->processMemoryFile("Nested Form",bytes.data(),bytes.size());
    auto resources=pdf->getAllPages().front().getKey("/Resources");
    auto outer=stream(*pdf,"/Inner Do",
        "<< /Subtype /Form /BBox [0 0 12 4] /Resources << /XObject <<>> >> >>");
    auto inner=stream(*pdf,"/Half gs 1 0 0 rg BT /F 4 Tf 0 1 Td <002d> Tj ET "
        "2 0 0 2 8 0 cm /Plain Do","<< /Subtype /Form /BBox [0 0 12 4] >>");
    outer.getDict().getKey("/Resources").getKey("/XObject").replaceKey("/Inner",inner);
    resources.getKey("/XObject").replaceKey("/Outer",outer);
    CHECK(write_pdf(filename,write(*pdf)));
    quantapdf_document *document=nullptr;
    quantapdf_page *page=nullptr;
    quantapdf_text_page *text=nullptr;
    quantapdf_image_page *images=nullptr;
    quantapdf_bitmap *bitmap=nullptr;
    OK(quantapdf_open(filename.c_str(),nullptr,&document));
    CHECK(std::remove(filename.c_str())==0);
    OK(quantapdf_load_page(document,0,&page));
    const quantapdf_render_options full{72,0,0,{},1};
    OK(quantapdf_render_page_with_options(page,&full,&bitmap));
    OK(quantapdf_extract_structured_text(page,&text));
    OK(quantapdf_extract_images(page,&images));
    quantapdf_drop_page(page);
    quantapdf_close(document);
    quantapdf_text_span_info span{};
    span.struct_size=sizeof(span);
    OK(quantapdf_text_get_span_info(text,0,0,0,&span));
    CHECK(span.argb==UINT32_C(0x80ff0000));
    quantapdf_drop_text_page(text);
    quantapdf_image_info info{};
    info.struct_size=sizeof(info);
    OK(quantapdf_image_get_info(images,0,&info));
    CHECK(info.quad.ul.x==8 && info.quad.ul.y==2 && info.has_alpha);
    quantapdf_drop_image_page(images);
    const unsigned char *data=nullptr;
    size_t size=0;
    OK(quantapdf_bitmap_data(bitmap,&data,&size));
    const unsigned char yellow[]={255,255,0,128};
    CHECK(size==12*4*4 && std::memcmp(data+(2*12+8)*4,yellow,4)==0);
    quantapdf_drop_bitmap(bitmap);
    return EXIT_SUCCESS;
}

int form_xobject_cases(const std::string& filename)
{
    using namespace native_form_fixture;
    CHECK(inherited_form_resources(filename)==EXIT_SUCCESS);
    const auto render=[&](const std::string& bytes,const quantapdf_render_options& options,
                          std::vector<unsigned char>& pixels,quantapdf_status expected=QUANTAPDF_OK) {
        CHECK(write_pdf(filename,bytes));
        quantapdf_document *document=nullptr;
        quantapdf_page *page=nullptr;
        OK(quantapdf_open(filename.c_str(),nullptr,&document));
        CHECK(std::remove(filename.c_str())==0);
        OK(quantapdf_load_page(document,0,&page));
        quantapdf_bitmap *bitmap=reinterpret_cast<quantapdf_bitmap*>(uintptr_t(1));
        const auto result=quantapdf_render_page_with_options(page,&options,&bitmap);
        quantapdf_drop_page(page);
        quantapdf_close(document);
        if(result!=expected)std::fprintf(stderr,"Form render at %g dpi returned %d, expected %d\n",
            double(options.dpi),int(result),int(expected));
        CHECK(result==expected);
        if(result!=QUANTAPDF_OK) {
            CHECK(bitmap==nullptr);
            return EXIT_SUCCESS;
        }
        const unsigned char *data=nullptr;
        size_t size=0;
        OK(quantapdf_bitmap_data(bitmap,&data,&size));
        pixels.assign(data,data+size);
        quantapdf_drop_bitmap(bitmap);
        return EXIT_SUCCESS;
    };
    const quantapdf_render_options full{72,0,0,{},1};
    std::vector<unsigned char> actual,reference;
    // Explicitly check every sample-aligned pixel. Both calls draw far
    // outside the BBox and change the local color, clip and transform.
    const auto tiles=simple(
        "1 0 0 rg q 2 1 8 6 re W n /Half gs /Tile Do "
        "0 0 1 rg 1 0 0 1 6 0 cm /Tile Do Q 0 0 1 8 re f",
        "-5 -5 20 20 re f 1 g 0 0 1 1 re W n 1 0 0 1 7 0 cm",
        "/BBox [0 0 4 4] /Matrix [1 0 0 1 1 2]");
    CHECK(render(tiles,full,actual)==EXIT_SUCCESS);
    CHECK(actual.size()==12u*8u*4u);
    for(size_t y=0;y<8u;++y)for(size_t x=0;x<12u;++x) {
        std::array<unsigned char,4> expected{};
        if(x==0)expected={255,0,0,255};
        if(y>=2 && y<6) {
            if(x>=2 && x<5)expected={255,0,0,128};
            if(x>=7 && x<10)expected={0,0,255,128};
        }
        CHECK(std::memcmp(actual.data()+(y*12+x)*4,expected.data(),4)==0);
    }
    const std::string prefix="q 0 0 1 RG 1 0 0 rg [1 .5] .25 d /Half gs 1 0 0 1 2 1 cm ";
    const std::string body="-1 -1 7 7 re f 0 1 m 6 3 l S 0 g 2 w";
    const std::string suffix=" 0 6 m 9 6 l S Q";
    const auto shear=simple(prefix+"/Tile Do"+suffix,body,"/BBox [0 0 4 4] /Matrix [-1 .25 .5 1 5 0]");
    const auto flat=simple(prefix+"q -1 .25 .5 1 5 0 cm 0 0 4 4 re W n "+body+" Q"+suffix,"");
    const auto text=mixed(false),flat_text=mixed(true);
    for(auto options:{full,quantapdf_render_options{144,0,0,{},0},
                           quantapdf_render_options{108,90,1,{1,0,9,4},1}}) {
        CHECK(render(shear,options,actual)==EXIT_SUCCESS);
        CHECK(render(flat,options,reference)==EXIT_SUCCESS && reference==actual);
        CHECK(render(flat_text,options,reference)==EXIT_SUCCESS);
        CHECK(render(text,options,actual)==EXIT_SUCCESS && reference==actual);
    }
    const std::string invoke="0 0 1 1 re f q /Tile Do Q";
    CHECK(render(simple(invoke,"/Half gs 1 0 0 rg 0 0 4 4 re f","/BBox [0 0 4 4]",2),
        full,actual)==EXIT_SUCCESS);
    CHECK(actual[(5*12+2)*4]==255 && actual[(5*12+2)*4+3]==128);
    CHECK(render(simple(invoke,"0 0 2 2 re f","/BBox [0 0 4 4]",32),full,actual)==EXIT_SUCCESS);
    CHECK(render(simple(invoke,"","/BBox [0 0 4 4]",33),full,actual,QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    for(auto bad:{"Q","q","0 0 m","BT","0 0 1 1 re W","/Tile Do","/Missing Do","/Half gs 1 0 m /Tile Do"}) {
        CHECK(render(simple(invoke,bad),full,actual,QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    }
    for(auto bad:{"","/BBox [0 0 1]","/BBox [0 /Bad 1 1]","/BBox [0 0 1 1] /Resources 5",
                  "/BBox [0 0 1 1] /Matrix [1 0 0 1 2]"}) {
        CHECK(render(simple(invoke,"",bad),full,actual,QUANTAPDF_ERROR_FORMAT)==EXIT_SUCCESS);
    }
    CHECK(render(simple(invoke,"/Half gs","/BBox [0 0 2 2] /Resources <<>>"),
        full,actual,QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    for(auto bad:{"/Group << /S /Transparency >>","/OC <<>>","/FormType 2","/Ref <<>>",
                  "/Resources << /ColorSpace << /DefaultRGB /DeviceGray >> >>"}) {
        CHECK(render(simple(invoke,"0 0 2 2 re f",std::string("/BBox [0 0 4 4] ")+bad),
            full,actual,QUANTAPDF_ERROR_UNSUPPORTED)==EXIT_SUCCESS);
    }
    return EXIT_SUCCESS;
}

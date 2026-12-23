#include <quantapdf/quantapdf.h>
#include "native_cjk_fixture.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

bool write_pdf(const std::string& filename,const std::string& content);

#define CHECK(e) do { if(!(e)) { \
    std::fprintf(stderr,"Content edit failed at %d: %s\n",__LINE__,#e); \
    return EXIT_FAILURE; \
} } while(0)
#define OK(e) do { auto status_=(e); if(status_!=QUANTAPDF_OK) { \
    std::fprintf(stderr,"Content edit failed at %d: %s returned %d\n",__LINE__,#e,int(status_)); \
    return EXIT_FAILURE; \
} } while(0)

namespace {
using Obj=QPDFObjectHandle;

int open_edit(const std::string& path,const std::string& bytes,quantapdf_pdf_edit **edit)
{
    CHECK(write_pdf(path,bytes));
    quantapdf_document *doc=nullptr;
    OK(quantapdf_open(path.c_str(),nullptr,&doc));
    CHECK(std::remove(path.c_str())==0);
    OK(quantapdf_pdf_edit_begin(doc,edit));
    quantapdf_close(doc);
    return EXIT_SUCCESS;
}

int inspect(const std::string& path,quantapdf_output *output,int count,auto check_page)
{
    OK(quantapdf_output_save_file(output,path.c_str()));
    quantapdf_document *doc=nullptr;
    OK(quantapdf_open(path.c_str(),nullptr,&doc));
    CHECK(std::remove(path.c_str())==0);
    int pages=0;OK(quantapdf_page_count(doc,&pages));CHECK(pages==count);
    for(int i=0;i<count;++i) {
        quantapdf_page *page=nullptr;
        OK(quantapdf_load_page(doc,i,&page));
        quantapdf_bitmap *bitmap=nullptr;
        const quantapdf_render_options options{72,0,0,{},0};
        OK(quantapdf_render_page_with_options(page,&options,&bitmap));
        const unsigned char *data=nullptr;
        size_t size=0;
        OK(quantapdf_bitmap_data(bitmap,&data,&size));
        CHECK(check_page(page,i,data,size)==EXIT_SUCCESS);
        quantapdf_drop_bitmap(bitmap);
        quantapdf_drop_page(page);
    }
    quantapdf_close(doc);
    return EXIT_SUCCESS;
}

int grid_font(quantapdf_composer *composer,quantapdf_composer_embedded_text_options& style)
{
    const auto path=std::filesystem::path(__FILE__).parent_path().parent_path()/
        "fixtures"/"fonts"/"QuantaGridEdit.ttf";
    std::ifstream file(path,std::ios::binary);
    std::vector<unsigned char> program{std::istreambuf_iterator<char>(file),{}};
    const quantapdf_composer_font_options font{sizeof(font)};
    OK(quantapdf_composer_add_font(composer,program.data(),program.size(),&font,&style.font_id));
    style.struct_size=sizeof(style);style.font_size=16;
    style.line_height_multiplier=1;style.wrap=1;style.argb=0xff0000ffu;
    return EXIT_SUCCESS;
}

int patch(quantapdf_composer **composer,bool text)
{
    OK(quantapdf_composer_create(nullptr,composer));
    const quantapdf_composer_page_options page{sizeof(page),text?16.f:4.f,text?32.f:4.f,0xffff00ffu};
    size_t index=0;
    OK(quantapdf_composer_add_page(*composer,&page,&index));
    const quantapdf_rect box{0,0,page.width_points,page.height_points};
    if(text) {
        quantapdf_composer_embedded_text_options style{};
        CHECK(grid_font(*composer,style)==EXIT_SUCCESS);
        OK(quantapdf_composer_draw_embedded_text(*composer,index,"一丁",&box,&style));
    } else {
        unsigned char samples[]={0,255,0};
        quantapdf_composer_raster rgb{};
        rgb.struct_size=sizeof(rgb);rgb.format=QUANTAPDF_COMPOSER_RASTER_RGB24;
        rgb.width=rgb.height=1;rgb.stride=rgb.size=3;rgb.pixels=samples;
        quantapdf_composer_image_id id=0;
        OK(quantapdf_composer_add_raster(*composer,&rgb,&id));
        const quantapdf_composer_image_options options{QUANTAPDF_COMPOSER_IMAGE_FIT_STRETCH,0};
        OK(quantapdf_composer_draw_image(*composer,index,id,&box,&options));
    }
    return EXIT_SUCCESS;
}

std::string shared_pages()
{
    auto pdf=QPDF::create();
    pdf->emptyPDF();
    auto pages=pdf->getRoot().getKey("/Pages");
    auto rgb=pdf->newStream(std::string("\xff\0\0",3));
    auto spec=Obj::parse("<< /Type /XObject /Subtype /Image /Width 1 /Height 1 "
                         "/ColorSpace /DeviceRGB /BitsPerComponent 8 >>");
    for(const auto& [k,v]:spec.getDictAsMap())rgb.getDict().replaceKey(k,v);
    auto rs=Obj::newDictionary();
    rs.replaceKey("/XObject",Obj::newDictionary({{"/QPContent0",rgb}}));
    pages.replaceKey("/Resources",pdf->makeIndirectObject(rs));
    auto source=pdf->makeIndirectObject(Obj::newArray({
        pdf->newStream("q 2 0 0 2 0 0 cm 0 0 1 rg 1 1 2 2 re f Q q 4 0 0 4 1 10 cm /QPContent0"),
        pdf->newStream("Do Q q 4 0 0 4 12 10 cm /QPContent0 Do Q 0 0 1 1 re f")}));
    auto kids=Obj::newArray();
    for(int i=0;i<2;++i) {
        auto page=pdf->makeIndirectObject(Obj::parse("<< /Type /Page /MediaBox [0 0 20 16] >>"));
        page.replaceKey("/Parent",pages);
        page.replaceKey("/Contents",source);kids.appendItem(page);
    }
    pages.replaceKey("/Kids",kids);pages.replaceKey("/Count",Obj::newInteger(2));
    return native_form_fixture::write(*pdf);
}

int hit(quantapdf_pdf_edit *edit,double x,double y,size_t expected,float dpi=72,int page=0)
{
    size_t index=42;
    OK(quantapdf_pdf_edit_hit_test(edit,page,{x,y},dpi,&index));
    if(index!=expected)
        std::fprintf(stderr,"At (%g,%g) %g dpi expected %zu, got %zu\n",x,y,dpi,expected,index);
    CHECK(index==expected);
    return EXIT_SUCCESS;
}

int image_and_path(const std::string& path)
{
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,shared_pages(),&edit)==EXIT_SUCCESS);
    size_t n=0;
    OK(quantapdf_pdf_edit_page_objects(edit,0,nullptr,0,&n));CHECK(n==4);
    quantapdf_page_object_kind kinds[4]{};
    OK(quantapdf_pdf_edit_page_objects(edit,0,kinds,2,&n));
    CHECK(n==4 && kinds[0]==QUANTAPDF_PAGE_OBJECT_PATH && kinds[1]==QUANTAPDF_PAGE_OBJECT_IMAGE && kinds[2]==0);
    CHECK(quantapdf_pdf_edit_object_delete(edit,0,4)==QUANTAPDF_ERROR_ARGUMENT);
    CHECK(quantapdf_pdf_edit_object_move(edit,0,0,{NAN,0})==QUANTAPDF_ERROR_ARGUMENT);
    CHECK(hit(edit,2,3,1)==EXIT_SUCCESS);
    CHECK(hit(edit,13,3,2)==EXIT_SUCCESS);
    CHECK(hit(edit,8,9,SIZE_MAX)==EXIT_SUCCESS);
    quantapdf_output *before=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&before));
    OK(quantapdf_pdf_edit_object_move(edit,0,0,{6,-2}));
    OK(quantapdf_pdf_edit_object_delete(edit,0,3));
    quantapdf_composer *replacement=nullptr;
    CHECK(patch(&replacement,false)==EXIT_SUCCESS);
    OK(quantapdf_pdf_edit_object_replace(edit,0,1,{2,2},replacement));
    quantapdf_drop_composer(replacement);
    OK(quantapdf_pdf_edit_page_objects(edit,0,kinds,4,&n));
    CHECK(n==3 && kinds[1]==QUANTAPDF_PAGE_OBJECT_FORM && kinds[2]==QUANTAPDF_PAGE_OBJECT_IMAGE);
    OK(quantapdf_pdf_edit_object_move(edit,0,1,{2,1}));
    OK(quantapdf_pdf_edit_object_move(edit,0,2,{1,-1}));
    CHECK(hit(edit,2,3,SIZE_MAX)==EXIT_SUCCESS);
    CHECK(hit(edit,2,3,1,72,1)==EXIT_SUCCESS);
    CHECK(hit(edit,4,3,1,108)==EXIT_SUCCESS);
    CHECK(hit(edit,8,9,0,144)==EXIT_SUCCESS);
    quantapdf_output *after=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&after));
    quantapdf_drop_pdf_edit(edit);
    for(auto output:{before,after}) {
        CHECK(inspect(path,output,2,[&](quantapdf_page*,int page,const unsigned char *data,size_t size) {
            CHECK(size==20*16*3);
            const bool changed=output==after && page==0;
            for(int y=0;y<16;++y)for(int x=0;x<20;++x) {
                auto inside=[&](int l,int t){return x>=l && x<l+4 && y>=t && y<t+4;};
                const bool blue=changed?inside(8,8):inside(2,10);
                const bool red=changed?inside(13,1):(inside(1,2)||inside(12,2));
                const bool green=changed && inside(4,3);
                const bool white=!red && !green && !blue && (changed || x || y!=15);
                auto px=data+(y*20+x)*3;
                CHECK(px[0]==(red||white?255:0) && px[1]==(green||white?255:0) && px[2]==(blue||white?255:0));
            }
            return EXIT_SUCCESS;
        })==EXIT_SUCCESS);
        quantapdf_drop_output(output);
    }
    return EXIT_SUCCESS;
}

int replace_text(const std::string& path)
{
    auto source=native_cjk::original(native_cjk::encoding,
        "BT /F 16 Tf 4 Tc [<8140> 5 <8141>] TJ ET "
        "BT <8140> ' 0 2 <8141> \" ET BT 40 0 Td <4848> Tj ET");
    auto pdf=QPDF::create();pdf->processMemoryFile("edit",source.data(),source.size());
    auto page=pdf->getAllPages().front();
    page.replaceKey("/MediaBox",Obj::parse("[0 0 96 48]"));
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,native_form_fixture::write(*pdf),&edit)==EXIT_SUCCESS);
    quantapdf_composer *replacement=nullptr;
    CHECK(patch(&replacement,true)==EXIT_SUCCESS);
    OK(quantapdf_pdf_edit_object_replace(edit,0,0,{8,4},replacement));
    quantapdf_drop_composer(replacement);
    OK(quantapdf_pdf_edit_object_delete(edit,0,1));
    OK(quantapdf_pdf_edit_object_move(edit,0,1,{2,-4}));
    CHECK(hit(edit,11,11,0)==EXIT_SUCCESS);
    CHECK(hit(edit,11,22,0)==EXIT_SUCCESS);
    CHECK(hit(edit,8,4,SIZE_MAX)==EXIT_SUCCESS);
    CHECK(hit(edit,53,32,1)==EXIT_SUCCESS);
    quantapdf_output *result=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&result));
    CHECK(patch(&replacement,false)==EXIT_SUCCESS);
    OK(quantapdf_pdf_edit_object_replace(edit,0,0,{5,9},replacement));
    quantapdf_drop_composer(replacement);
    quantapdf_output *second=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&second));
    quantapdf_drop_pdf_edit(edit);
    CHECK(inspect(path,result,1,[](quantapdf_page *page,int,const unsigned char *data,size_t size) {
        CHECK(size==96*48*3);
        char *raw=nullptr;
        size_t bytes=0;
        OK(quantapdf_extract_text(page,&raw,&bytes));
        std::string text(raw,bytes);quantapdf_free(raw);
        std::erase_if(text,[](char c){return c=='\n'||c=='\r'||c==' ';});
        CHECK(text=="一丁HH");
        auto pixel=[&](int x,int y,unsigned rgb) {
            const auto p=data+3*(96*y+x);
            return 65536u*p[0]+256u*p[1]+p[2]==rgb;
        };
        CHECK(pixel(11,11,0xff) && pixel(11,22,0xff));
        CHECK(pixel(8,4,0xffffff) && pixel(43,32,0) && pixel(53,32,0));
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    quantapdf_drop_output(result);
    CHECK(inspect(path,second,1,[](quantapdf_page *page,int,const unsigned char *data,size_t size) {
        CHECK(size==96*48*3);
        char *raw=nullptr;
        size_t bytes=0;
        OK(quantapdf_extract_text(page,&raw,&bytes));
        std::string text(raw,bytes);quantapdf_free(raw);
        std::erase_if(text,[](char c){return c=='\n'||c=='\r'||c==' ';});
        CHECK(text=="HH");
        const auto p=data+3*(9*96+5);
        CHECK(p[0]==0 && p[1]==255 && p[2]==0);
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    quantapdf_drop_output(second);
    return EXIT_SUCCESS;
}

int rotated_page(const std::string& path)
{
    const std::string image="BI /W 1 /H 1 /BPC 8 /CS /RGB ID "+std::string("\0\0\xff",3)+" EI Q ";
    auto source=native_form_fixture::simple("q 2 0 0 2 2 3 cm 0 0 1 1 re f Q "
        "q 2 0 0 2 8 3 cm "+image+"q 2 0 0 2 8 7 cm "+image,"");
    auto pdf=QPDF::create();pdf->processMemoryFile("rotated",source.data(),source.size());
    auto page=pdf->getAllPages().front();
    page.replaceKey("/MediaBox",Obj::parse("[1 2 13 10]"));
    page.replaceKey("/UserUnit",Obj::newInteger(2));
    page.replaceKey("/Rotate",Obj::newInteger(90));
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,native_form_fixture::write(*pdf),&edit)==EXIT_SUCCESS);
    quantapdf_page_object_kind kinds[3]{};
    size_t count=0;
    OK(quantapdf_pdf_edit_page_objects(edit,0,kinds,3,&count));
    CHECK(count==3 && kinds[1]==QUANTAPDF_PAGE_OBJECT_IMAGE && kinds[2]==QUANTAPDF_PAGE_OBJECT_IMAGE);
    OK(quantapdf_pdf_edit_object_move(edit,0,0,{6,4}));
    quantapdf_composer *replacement=nullptr;
    CHECK(patch(&replacement,false)==EXIT_SUCCESS);
    OK(quantapdf_pdf_edit_object_replace(edit,0,1,{4,16},replacement));
    quantapdf_drop_composer(replacement);
    OK(quantapdf_pdf_edit_object_move(edit,0,2,{1,2}));
    CHECK(hit(edit,9,7,0)==EXIT_SUCCESS);
    CHECK(hit(edit,5,17,1)==EXIT_SUCCESS);
    CHECK(hit(edit,12,17,2)==EXIT_SUCCESS);
    quantapdf_output *result=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&result));
    quantapdf_drop_pdf_edit(edit);
    CHECK(inspect(path,result,1,[](quantapdf_page*,int,const unsigned char *data,size_t size) {
        CHECK(size==16*24*3);
        for(int y=0;y<24;++y)for(int x=0;x<16;++x) {
            auto px=data+3*(y*16+x);
            auto inside=[&](int l,int t){return x>=l && x<l+4 && y>=t && y<t+4;};
            unsigned rgb=65536u*px[0]+256u*px[1]+px[2];
            CHECK(rgb==(inside(8,6)?0u:inside(4,16)?0xff00u:inside(11,16)?0xffu:0xffffffu));
        }
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    quantapdf_drop_output(result);
    return EXIT_SUCCESS;
}

int pick_layers(const std::string& path)
{
    const auto bytes=native_form_fixture::simple(
        "0 0 12 8 re f q 0 0 3 8 re W n 0 0 6 6 re f Q "
        "q 1 0 0 1 5 1 cm /Tile Do Q "
        "q 4 0 0 2 4 6 cm /Photo Do Q 9.5 0 .5 1 re f",
        "0 0 1 4 re 3 0 1 4 re f 1 0 2 1 re f");
    auto pdf=QPDF::create();pdf->processMemoryFile("layers",bytes.data(),bytes.size());
    auto photo=native_form_fixture::stream(*pdf,std::string(6,'\0'),
        "<< /Subtype /Image /Width 2 /Height 1 /BitsPerComponent 8 /ColorSpace /DeviceRGB >>");
    photo.getDict().replaceKey("/SMask",native_form_fixture::stream(*pdf,std::string("\xff\0",2),
        "<< /Subtype /Image /Width 2 /Height 1 /BitsPerComponent 8 /ColorSpace /DeviceGray >>"));
    pdf->getAllPages().front().getKey("/Resources").getKey("/XObject").replaceKey("/Photo",photo);
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,native_form_fixture::write(*pdf),&edit)==EXIT_SUCCESS);
    CHECK(hit(edit,2,4,1)==EXIT_SUCCESS);
    CHECK(hit(edit,3,4,0)==EXIT_SUCCESS);
    CHECK(hit(edit,5,4,2)==EXIT_SUCCESS);
    CHECK(hit(edit,6,6,2)==EXIT_SUCCESS);
    CHECK(hit(edit,6,4,0)==EXIT_SUCCESS);
    CHECK(hit(edit,4,1,3)==EXIT_SUCCESS);
    CHECK(hit(edit,7,1,0)==EXIT_SUCCESS);
    CHECK(hit(edit,9.2,7,4)==EXIT_SUCCESS);
    CHECK(hit(edit,9.2,7,0,144)==EXIT_SUCCESS);
    CHECK(hit(edit,9.8,7,4,144)==EXIT_SUCCESS);
    CHECK(hit(edit,12,7,SIZE_MAX)==EXIT_SUCCESS);
    CHECK(hit(edit,-0.01,5,SIZE_MAX)==EXIT_SUCCESS);
    size_t index=42;
    CHECK(quantapdf_pdf_edit_hit_test(edit,0,{NAN,1},72,&index)==QUANTAPDF_ERROR_ARGUMENT && index==SIZE_MAX);
    CHECK(quantapdf_pdf_edit_hit_test(edit,0,{1,1},0,&index)==QUANTAPDF_ERROR_ARGUMENT);
    CHECK(quantapdf_pdf_edit_hit_test(edit,0,{1,1},72,nullptr)==QUANTAPDF_ERROR_ARGUMENT);
    CHECK(quantapdf_pdf_edit_hit_test(edit,1,{1,1},72,&index)==QUANTAPDF_ERROR_ARGUMENT && index==SIZE_MAX);
    OK(quantapdf_pdf_edit_hit_test(edit,0,{5,4},72,&index));
    OK(quantapdf_pdf_edit_object_delete(edit,0,index));
    CHECK(hit(edit,5,4,0)==EXIT_SUCCESS);
    CHECK(hit(edit,4,1,2)==EXIT_SUCCESS);
    quantapdf_drop_pdf_edit(edit);
    const auto masked=native_graphics_fixture::create_alpha_group(
        "0 0 12 4 re f q /Alpha gs 0 0 12 4 re f Q "
        "q /Zero gs 0 0 12 4 re f Q 10 0 2 4 re f","0 0 3 2 re f");
    CHECK(open_edit(path,masked.bytes,&edit)==EXIT_SUCCESS);
    CHECK(hit(edit,1,3,1)==EXIT_SUCCESS);
    CHECK(hit(edit,6,3,0)==EXIT_SUCCESS);
    CHECK(hit(edit,11,3,3)==EXIT_SUCCESS);
    quantapdf_drop_pdf_edit(edit);
    return EXIT_SUCCESS;
}

int nested_forms(const std::string& path)
{
    const auto bytes=native_form_fixture::simple("/Tile Do q 1 0 0 1 6 0 cm /Tile Do Q",
        "0 0 1 rg 0 0 1 1 re f 1 0 0 rg 1 2 1 1 re f",
        "/BBox [0 0 2 4] /Matrix [2 0 0 1 0 1]",2);
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,bytes,&edit)==EXIT_SUCCESS);
    using Path=quantapdf_page_object_path;
    Path parent{2,{1,0}},leaf{};
    size_t count=0;
    quantapdf_page_object_kind kinds[2]{};
    OK(quantapdf_pdf_edit_path_objects(edit,0,&parent,kinds,2,&count));
    CHECK(count==2 && kinds[0]==QUANTAPDF_PAGE_OBJECT_PATH && kinds[1]==QUANTAPDF_PAGE_OBJECT_PATH);
    CHECK(hit(edit,6.5,6.5,1)==EXIT_SUCCESS);
    OK(quantapdf_pdf_edit_hit_test_path(edit,0,{6.5,6.5},144,&leaf));
    CHECK(leaf.depth==3 && leaf.indices[0]==1 && leaf.indices[1]==0 && leaf.indices[2]==0);
    CHECK(quantapdf_pdf_edit_path_objects(edit,0,&leaf,kinds,2,&count)==QUANTAPDF_ERROR_ARGUMENT && !count);
    OK(quantapdf_pdf_edit_path_move(edit,0,&leaf,{2,-1}));
    CHECK(hit(edit,6.5,6.5,SIZE_MAX)==EXIT_SUCCESS);
    CHECK(hit(edit,8.5,5.5,1)==EXIT_SUCCESS);
    quantapdf_output *moved=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&moved));
    quantapdf_composer *replacement=nullptr;
    CHECK(patch(&replacement,false)==EXIT_SUCCESS);
    OK(quantapdf_pdf_edit_path_replace(edit,0,&leaf,{6,3},replacement));
    quantapdf_drop_composer(replacement);
    quantapdf_output *replaced=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&replaced));
    Path image{};
    OK(quantapdf_pdf_edit_hit_test_path(edit,0,{6.5,3.5},72,&image));
    CHECK(image.depth==4 && image.indices[0]==1 && image.indices[1]==0 &&
          image.indices[2]==0 && image.indices[3]==0);
    OK(quantapdf_pdf_edit_path_objects(edit,0,&leaf,kinds,1,&count));
    CHECK(count==1 && kinds[0]==QUANTAPDF_PAGE_OBJECT_IMAGE);
    OK(quantapdf_pdf_edit_path_delete(edit,0,&image));
    OK(quantapdf_pdf_edit_path_objects(edit,0,&leaf,nullptr,0,&count));
    CHECK(count==0);
    OK(quantapdf_pdf_edit_path_delete(edit,0,&leaf));
    OK(quantapdf_pdf_edit_hit_test_path(edit,0,{8.5,4.5},72,&leaf));
    CHECK(leaf.depth==3 && leaf.indices[2]==0);
    OK(quantapdf_pdf_edit_hit_test_path(edit,0,{6.5,3.5},72,&image));
    CHECK(!image.depth && image.indices[0]==0);
    quantapdf_output *removed=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&removed));
    quantapdf_drop_pdf_edit(edit);
    for(auto output:{moved,replaced,removed}) {
        CHECK(inspect(path,output,1,[&](quantapdf_page*,int,const unsigned char *data,size_t size) {
            CHECK(size==12*8*3);
            for(int y=0;y<8;++y)for(int x=0;x<12;++x) {
                const auto p=data+3*(12*y+x);
                const unsigned rgb=65536u*p[0]+256u*p[1]+p[2];
                const bool red=(x==2 || x==3 || x==8 || x==9) && y==4;
                const bool blue=(x<2 && y==6) || (output==moved && (x==8 || x==9) && y==5);
                const bool green=output==replaced && x>=6 && x<10 && y>=3 && y<7;
                CHECK(rgb==(red?0xff0000u:blue?0xffu:green?0xff00u:0xffffffu));
            }
            return EXIT_SUCCESS;
        })==EXIT_SUCCESS);
        quantapdf_drop_output(output);
    }
    return EXIT_SUCCESS;
}

int nested_text(const std::string& path)
{
    const auto bytes=native_cjk::original(native_cjk::encoding,
        "BT /F 16 Tf <8140> Tj ET BT 40 0 Td <48> Tj ET",native_cjk::unicode_map,true);
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,bytes,&edit)==EXIT_SUCCESS);
    quantapdf_page_object_path leaf{};
    OK(quantapdf_pdf_edit_hit_test_path(edit,0,{41,4},72,&leaf));
    CHECK(leaf.depth==2 && leaf.indices[0]==0 && leaf.indices[1]==1);
    leaf.indices[1]=0;
    OK(quantapdf_pdf_edit_path_delete(edit,0,&leaf));
    quantapdf_output *result=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&result));
    quantapdf_drop_pdf_edit(edit);
    CHECK(inspect(path,result,1,[](quantapdf_page *page,int,const unsigned char *data,size_t size) {
        CHECK(size==96*16*3 && data[3*(96*4+41)]==0);
        char *raw=nullptr;
        size_t bytes=0;
        OK(quantapdf_extract_text(page,&raw,&bytes));
        std::string text(raw,bytes);quantapdf_free(raw);
        std::erase_if(text,[](char c){return c=='\n'||c=='\r'||c==' ';});
        CHECK(text=="H");
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    quantapdf_drop_output(result);
    return EXIT_SUCCESS;
}

int reflow_text(const std::string& path)
{
    const auto source=native_cjk::original(native_cjk::encoding,
        "BT /F 16 Tf <8140> Tj ET BT 40 0 Td <8141> Tj ET BT 80 0 Td <48> Tj ET");
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,source,&edit)==EXIT_SUCCESS);
    quantapdf_composer *fonts=nullptr;
    OK(quantapdf_composer_create(nullptr,&fonts));
    quantapdf_composer_embedded_text_options style{};
    CHECK(grid_font(fonts,style)==EXIT_SUCCESS);
    quantapdf_pdf_text_frame frames[]={{{1,{0}},{0,0,16,16}},{{1,{1}},{32,0,72,16}}};
    auto flow=[&](const char* text) {
        return quantapdf_pdf_edit_reflow_text(edit,0,frames,2,text,fonts,&style);
    };
    OK(flow("一丁H"));
    CHECK(hit(edit,3,7,0)==EXIT_SUCCESS && hit(edit,35,2,1)==EXIT_SUCCESS);
    CHECK(hit(edit,49,4,1)==EXIT_SUCCESS && hit(edit,81,4,2)==EXIT_SUCCESS);
    frames[0].bounds.x1=24;
    OK(flow("H HHH"));
    CHECK(hit(edit,1,4,0)==EXIT_SUCCESS && hit(edit,13,4,SIZE_MAX)==EXIT_SUCCESS);
    CHECK(hit(edit,33,4,1)==EXIT_SUCCESS && hit(edit,49,4,1)==EXIT_SUCCESS);
    frames[0].bounds.x1=16;
    OK(flow("一丁H"));
    CHECK(flow("一丁一丁")==QUANTAPDF_ERROR_UNSUPPORTED);
    CHECK(flow("一\n丁\nH")==QUANTAPDF_ERROR_UNSUPPORTED);
    CHECK(flow("一\x80")==QUANTAPDF_ERROR_FORMAT);
    CHECK(flow("一Z")==QUANTAPDF_ERROR_FORMAT);
    frames[1].path.indices[0]=0;
    CHECK(flow("H")==QUANTAPDF_ERROR_ARGUMENT);
    frames[1].path.indices[0]=3;
    CHECK(flow("H")==QUANTAPDF_ERROR_ARGUMENT);
    frames[1].path.indices[0]=1;
    frames[1].bounds.y0=NAN;
    CHECK(flow("H")==QUANTAPDF_ERROR_ARGUMENT);
    frames[1].bounds.y0=0;
    style.wrap=0;
    CHECK(flow("H")==QUANTAPDF_ERROR_ARGUMENT);
    style.wrap=1;
    style.graphics_state_id=1;
    CHECK(flow("H")==QUANTAPDF_ERROR_UNSUPPORTED);
    style.graphics_state_id=0;
    quantapdf_output *full=nullptr,*shorter=nullptr,*empty=nullptr,*again=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&full));
    OK(flow("H"));
    CHECK(hit(edit,35,2,SIZE_MAX)==EXIT_SUCCESS);
    OK(quantapdf_pdf_edit_snapshot(edit,&shorter));
    OK(flow(""));
    OK(quantapdf_pdf_edit_snapshot(edit,&empty));
    size_t count=0;
    quantapdf_page_object_kind kinds[3]{};
    OK(quantapdf_pdf_edit_page_objects(edit,0,kinds,3,&count));
    CHECK(count==3 && kinds[0]==QUANTAPDF_PAGE_OBJECT_TEXT && kinds[1]==QUANTAPDF_PAGE_OBJECT_TEXT);
    frames[0].bounds.x1=7;
    style.alignment=QUANTAPDF_COMPOSER_TEXT_ALIGN_RIGHT;
    OK(flow("丁"));
    CHECK(hit(edit,59,2,1)==EXIT_SUCCESS);
    frames[0].bounds.x1=16;
    OK(flow("H\r\n一"));
    quantapdf_drop_composer(fonts);
    OK(quantapdf_pdf_edit_snapshot(edit,&again));
    quantapdf_drop_pdf_edit(edit);
    for(auto output:{full,shorter,empty,again}) {
        CHECK(inspect(path,output,1,[&](quantapdf_page *page,int,const unsigned char *data,size_t size) {
            CHECK(size==96*16*3);
            char *raw=nullptr;size_t bytes=0;
            OK(quantapdf_extract_text(page,&raw,&bytes));
            std::string text(raw,bytes);quantapdf_free(raw);
            std::erase_if(text,[](char c){return c=='\n'||c=='\r'||c==' ';});
            CHECK(text==(output==full?"一丁HH":output==shorter?"HH":output==empty?"H":"H一H"));
            auto blue=[&](int x,int y) {
                const auto p=data+3*(y*96+x);
                return p[0]==0 && p[1]==0 && p[2]==255;
            };
            CHECK(data[3*(96*4+81)+2]==0);
            if(output==full)CHECK(blue(3,7) && blue(35,2) && blue(49,4));
            if(output==shorter)CHECK(blue(1,4) && !blue(35,2));
            if(output==empty)CHECK(!blue(1,4) && !blue(35,2));
            if(output==again)CHECK(blue(9,4) && blue(59,7));
            return EXIT_SUCCESS;
        })==EXIT_SUCCESS);
        quantapdf_drop_output(output);
    }
    return EXIT_SUCCESS;
}

int reflow_forms(const std::string& path)
{
    const auto source=native_cjk::original(native_cjk::encoding,
        "BT /F 16 Tf <48> Tj ET BT 40 0 Td <48> Tj ET",native_cjk::unicode_map,true);
    auto pdf=QPDF::create();
    pdf->processMemoryFile("three copies",source.data(),source.size());
    auto page=pdf->getAllPages().front();
    page.replaceKey("/MediaBox",Obj::parse("[0 0 96 48]"));
    page.replaceKey("/Contents",pdf->newStream(
        "/Tile Do q 1 0 0 1 0 16 cm /Tile Do Q q 1 0 0 1 0 32 cm /Tile Do Q"));
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,native_form_fixture::write(*pdf),&edit)==EXIT_SUCCESS);
    quantapdf_composer *fonts=nullptr;
    OK(quantapdf_composer_create(nullptr,&fonts));
    quantapdf_composer_embedded_text_options style{};
    CHECK(grid_font(fonts,style)==EXIT_SUCCESS);
    style.alignment=QUANTAPDF_COMPOSER_TEXT_ALIGN_CENTER;
    // Read the top invocation first. Two leaves share one parent, the
    // third leaf is in a different invocation and the bottom stays intact.
    quantapdf_pdf_text_frame frames[]={
        {{2,{2,0}},{0,0,24,16}},{{2,{2,1}},{32,0,56,16}},{{2,{1,1}},{32,16,56,32}}};
    auto flow=[&]() {
        return quantapdf_pdf_edit_reflow_text(edit,0,frames,3,"一丁一",fonts,&style);
    };
    frames[2].path.indices[1]=2;
    CHECK(flow()==QUANTAPDF_ERROR_ARGUMENT);
    CHECK(hit(edit,1,4,2)==EXIT_SUCCESS);
    frames[2].path.depth=1;
    CHECK(flow()==QUANTAPDF_ERROR_ARGUMENT);
    frames[2].path={2,{1,1}};
    OK(flow());
    // Repeated editing must not keep earlier copies reachable. The two
    // selected invocations still coexist with the original shared Form.
    for(int i=0;i<8;++i)OK(flow());
    OK(quantapdf_pdf_edit_reflow_text(edit,0,frames,1,"一",fonts,&style));
    quantapdf_drop_composer(fonts);
    quantapdf_pdf_paragraph_frame *detected=nullptr;
    size_t n=0;
    char *strings=nullptr;
    OK(quantapdf_pdf_edit_detect_paragraphs(edit,0,&detected,&n,&strings));
    CHECK(n==6 && detected[4].frame.path.depth==2 && detected[4].frame.path.indices[0]==2 &&
          detected[4].frame.path.indices[1]==0 && detected[4].frame.bounds.y0==0);
    CHECK(std::string(strings+detected[4].text_offset)=="一");
    quantapdf_free(strings);
    quantapdf_free(detected);
    quantapdf_page_object_path leaf{};
    OK(quantapdf_pdf_edit_hit_test_path(edit,0,{39,23},72,&leaf));
    CHECK(leaf.depth==2 && leaf.indices[0]==1 && leaf.indices[1]==1);
    quantapdf_output *result=nullptr;
    OK(quantapdf_pdf_edit_snapshot(edit,&result));
    quantapdf_drop_pdf_edit(edit);
    const unsigned char* serialized=nullptr;
    size_t length=0;
    OK(quantapdf_output_data(result,&serialized,&length));
    {
        auto saved=QPDF::create();
        saved->processMemoryFile("reflow",reinterpret_cast<const char*>(serialized),length);
        auto forms=saved->getAllPages().front().getKey("/Resources").getKey("/XObject");
        CHECK(forms.getKeys().size()==3u);
    }
    CHECK(inspect(path,result,1,[](quantapdf_page*,int,const unsigned char *data,size_t size) {
        CHECK(size==96*48*3);
        auto pixel=[&](int x,int y) {
            auto p=data+3*(96*y+x);
            return 65536u*p[0]+256u*p[1]+p[2];
        };
        CHECK(pixel(7,7)==255 && pixel(39,2)==255 && pixel(39,23)==255);
        CHECK(pixel(1,20)==0 && pixel(1,36)==0 && pixel(41,36)==0);
        CHECK(pixel(1,4)==0xffffff && pixel(41,20)==0xffffff);
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    quantapdf_drop_output(result);
    return EXIT_SUCCESS;
}

std::string paragraph_pages()
{
    const auto source=native_cjk::original(native_cjk::encoding,
        "BT /F 16 Tf 0 64 Td <8140> Tj ET BT 0 44 Td <8141> Tj ET BT <48> Tj ET",
        native_cjk::unicode_map,false,"",true);
    auto pdf=QPDF::create();
    pdf->processMemoryFile("paragraphs",source.data(),source.size());
    auto page=pdf->getAllPages().front();
    page.replaceKey("/MediaBox",Obj::parse("[0 0 96 80]"));
    auto root=pdf->getRoot();
    auto pages=root.getKey("/Pages");
    auto second=pdf->makeIndirectObject(page.unsafeShallowCopy());
    pages.replaceKey("/Kids",Obj::newArray({page,second}));
    pages.replaceKey("/Count",Obj::newInteger(2));
    root.replaceKey("/Metadata",pdf->newStream("private-metadata"));
    auto file=Obj::parse("<< /Type /Filespec /F (private.txt) /EF << >> >>");
    file.getKey("/EF").replaceKey("/F",pdf->newStream("private-payload"));
    auto names=Obj::parse("<< /EmbeddedFiles << >> >>");
    names.getKey("/EmbeddedFiles").replaceKey("/Names",Obj::newArray({
        Obj::newString("private.txt"),pdf->makeIndirectObject(file)}));
    root.replaceKey("/Names",names);
    pdf->getTrailer().replaceKey("/Info",pdf->makeIndirectObject(Obj::parse("<< /Title (private-title) >>")));
    return native_form_fixture::write(*pdf);
}

int paragraph_edits(const std::string& path)
{
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,paragraph_pages(),&edit)==EXIT_SUCCESS);
    quantapdf_pdf_paragraph_frame *items=nullptr;
    size_t count=0;
    char *strings=nullptr;
    OK(quantapdf_pdf_edit_detect_paragraphs(edit,0,&items,&count,&strings));
    CHECK(count==3 && items[0].paragraph_index==0 && items[1].paragraph_index==0 &&
          items[2].paragraph_index==1);
    CHECK(std::string(strings+items[0].text_offset,items[0].text_size)=="中");
    CHECK(std::string(strings+items[1].text_offset)=="国");
    CHECK(items[0].font_size==16 && items[0].frame.bounds.x1==16 &&
          items[1].frame.bounds.y0==20 && items[1].frame.path.indices[0]==1);
    quantapdf_pdf_text_frame frames[]={items[0].frame,items[1].frame};
    quantapdf_free(items);
    quantapdf_free(strings);
    quantapdf_composer *fonts=nullptr;
    quantapdf_composer_embedded_text_options style{};
    OK(quantapdf_composer_create(nullptr,&fonts));
    CHECK(grid_font(fonts,style)==EXIT_SUCCESS);
    quantapdf_pdf_flow_page pages[]={{1,frames,2},{0,frames,2}};
    auto flow=[&](const char *s) {
        return quantapdf_pdf_edit_reflow_pages(edit,pages,2,s,fonts,&style);
    };
    OK(flow("一丁丁一"));
    CHECK(flow("中国中国中")==QUANTAPDF_ERROR_UNSUPPORTED);
    pages[1].page_index=1;
    CHECK(flow("中国")==QUANTAPDF_ERROR_ARGUMENT);
    pages[1].page_index=0;
    quantapdf_pdf_text_frame invalid={{1,{6}},{0,0,16,16}};
    pages[1].frames=&invalid;
    pages[1].frame_count=1;
    CHECK(flow("中国")==QUANTAPDF_ERROR_ARGUMENT);
    quantapdf_drop_composer(fonts);
    OK(quantapdf_pdf_edit_detect_paragraphs(edit,1,&items,&count,&strings));
    CHECK(count==3 && items[1].paragraph_index==0 && std::string(strings)=="一");
    quantapdf_free(items);
    quantapdf_free(strings);
    quantapdf_pdf_redaction masks[]={{1,{0,0,16,16}},{0,{0.25,20.25,15.5,35.5}}};
    quantapdf_output *redacted=nullptr,*normal=nullptr,*native=nullptr;
    masks[0].bounds.x1=97;
    CHECK(quantapdf_pdf_edit_export_redacted_raster(edit,masks,2,72,&redacted)==QUANTAPDF_ERROR_ARGUMENT);
    CHECK(!redacted);
    CHECK(quantapdf_pdf_edit_export_redacted(edit,masks,2,&native)==QUANTAPDF_ERROR_ARGUMENT);
    CHECK(!native);
    masks[0].bounds.x1=16;
    OK(quantapdf_pdf_edit_export_redacted(edit,masks,2,&native));
    OK(quantapdf_pdf_edit_export_redacted_raster(edit,masks,2,72,&redacted));
    const unsigned char *red_bytes=nullptr;size_t red_size=0;
    OK(quantapdf_output_data(redacted,&red_bytes,&red_size));
    quantapdf_pdf_edit *image_edit=nullptr;
    CHECK(open_edit(path,std::string(reinterpret_cast<const char*>(red_bytes),red_size),&image_edit)==EXIT_SUCCESS);
    quantapdf_page_object_kind first{};
    OK(quantapdf_pdf_edit_page_objects(image_edit,0,&first,1,&count));
    CHECK(count==1 && first==QUANTAPDF_PAGE_OBJECT_IMAGE);
    OK(quantapdf_pdf_edit_detect_paragraphs(image_edit,0,&items,&count,&strings));
    CHECK(count==0 && !items && !strings);
    quantapdf_drop_pdf_edit(image_edit);
    OK(quantapdf_pdf_edit_snapshot(edit,&normal));
    quantapdf_drop_pdf_edit(edit);
    for(auto output:{normal,redacted,native}) {
        const bool masked=output!=normal;
        CHECK(inspect(path,output,2,[&](quantapdf_page* page,int index,const unsigned char *data,size_t size) {
            CHECK(size==96*80*3);
            char *raw=nullptr;
            size_t bytes=0;
            OK(quantapdf_extract_text(page,&raw,&bytes));
            std::string text(raw,bytes);
            quantapdf_free(raw);
            std::erase_if(text,[](char c){return c=='\n'||c=='\r'||c==' ';});
            CHECK(text==(output==redacted?"":masked?"丁H":index?"一丁H":"丁一H"));
            auto pixel=[&](int x,int y) {
                const auto p=data+3*(96*y+x);
                return p[0]*65536u+p[1]*256u+p[2];
            };
            CHECK(pixel(1,68)==0 && pixel(3,index?22:2)==255);
            CHECK(pixel(3,index?7:27)==(masked?0u:255u));
            return EXIT_SUCCESS;
        })==EXIT_SUCCESS);
        const unsigned char *bytes=nullptr;size_t size=0;
        OK(quantapdf_output_data(output,&bytes,&size));
        {
            auto pdf=QPDF::create();
            pdf->processMemoryFile("result",reinterpret_cast<const char*>(bytes),size);
            auto root=pdf->getRoot();
            CHECK(root.getKey("/Names").isNull()==masked && root.getKey("/Metadata").isNull()==masked);
            CHECK(pdf->getTrailer().getKey("/Info").isNull()==masked);
            // Include unreachable streams as well as resources on the page
            // tree. Use the ordinary snapshot as a positive control.
            bool found_payload=false,found_metadata=false;
            for(auto obj:pdf->getAllObjects())if(obj.isStream()) {
                auto decoded=obj.getStreamData();
                std::string stream(reinterpret_cast<const char*>(decoded->getBuffer()),decoded->getSize());
                found_payload|=stream.find("private-payload")!=std::string::npos;
                found_metadata|=stream.find("private-metadata")!=std::string::npos;
            }
            CHECK(found_payload==!masked && found_metadata==!masked);
            if(masked)for(int i=0;i<2;++i) {
                auto res=pdf->getAllPages().at(i).getKey("/Resources");
                auto objects=res.getKey("/XObject");
                if(output==native) {
                    CHECK(objects.isNull() || objects.getKeys().empty());
                    auto fonts=res.getKey("/Font");
                    CHECK(fonts.getKeys().size()==2u);
                    for(auto key:fonts.getKeys()) {
                        auto font=fonts.getKey(key);
                        auto map=font.getKey("/ToUnicode").getStreamData();
                        std::string mapping(reinterpret_cast<const char*>(map->getBuffer()),map->getSize());
                        CHECK(mapping.find("4E00")==std::string::npos && mapping.find("4e00")==std::string::npos);
                    }
                    continue;
                }
                CHECK(objects.getKeys().size()==1u);
                auto image=objects.getKey(*objects.getKeys().begin());
                CHECK(image.getDict().getKey("/Subtype").isNameAndEquals("/Image"));
                auto rgb=image.getStreamData();
                CHECK(rgb->getSize()==96u*80u*3u);
                const int top=i?0:20;
                for(int y=top;y<top+16;++y)for(int x=0;x<16;++x) {
                    auto sample=rgb->getBuffer()+3*(96*y+x);
                    CHECK(!sample[0] && !sample[1] && !sample[2]);
                }
            }
        }
        quantapdf_drop_output(output);
    }
    return EXIT_SUCCESS;
}

int native_redaction_text(const std::string& path)
{
    const auto source=native_cjk::original(native_cjk::encoding,
        "BT /F 16 Tf <48814048> Tj 3 Tr <8141> Tj ET",native_cjk::unicode_map,true,"",true);
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,source,&edit)==EXIT_SUCCESS);
    // Touch only a thin slice of 中 inside a Form. Its complete glyph must
    // disappear. The invisible 国 is outside the region and must also go.
    quantapdf_pdf_redaction mask{0,{15,7,17,9}};
    quantapdf_output *out=nullptr;
    OK(quantapdf_pdf_edit_export_redacted(edit,&mask,1,&out));
    quantapdf_drop_pdf_edit(edit);
    const unsigned char *bytes=nullptr;size_t size=0;
    OK(quantapdf_output_data(out,&bytes,&size));
    auto pdf=QPDF::create();
    pdf->processMemoryFile("redacted text",reinterpret_cast<const char*>(bytes),size);
    auto res=pdf->getAllPages().at(0).getKey("/Resources");
    CHECK(res.getKey("/XObject").isNull() || res.getKey("/XObject").getKeys().empty());
    auto fonts=res.getKey("/Font");
    CHECK(fonts.getKeys().size()==1);
    auto font=fonts.getKey(*fonts.getKeys().begin());
    CHECK(font.getKey("/BaseFont").getName().find("QuantaGrid")==std::string::npos);
    auto cid=font.getKey("/DescendantFonts").getArrayItem(0);
    auto ttf=cid.getKey("/FontDescriptor").getKey("/FontFile2").getStreamData();
    // Only glyph zero and H remain in the rebuilt TrueType program.
    auto data=ttf->getBuffer();
    const size_t length=ttf->getSize();
    CHECK(length>=12);
    auto u16=[&](size_t i){return unsigned(data[i])*256u+data[i+1];};
    bool checked=false,checked_rights=false;
    for(size_t i=0;i<u16(4);++i) {
        size_t pos=12+i*16;
        CHECK(pos+16<=length);
        const std::string tag(reinterpret_cast<const char*>(data+pos),4);
        size_t offset=size_t(u16(pos+8))*65536+u16(pos+10);
        if(tag=="maxp") {
            CHECK(offset<=length-6 && u16(offset+4)==2);
            checked=true;
        } else if(tag=="OS/2") {
            CHECK(offset<=length-10 && u16(offset+8)==8);
            checked_rights=true;
        }
    }
    CHECK(checked && checked_rights);
    CHECK(inspect(path,out,1,[](quantapdf_page* pg,int,const unsigned char *rgb,size_t n) {
        CHECK(n==96*16*3);
        char *text=nullptr;size_t size=0;
        OK(quantapdf_extract_text(pg,&text,&size));
        std::string visible(text,size);quantapdf_free(text);
        std::erase_if(visible,[](char c){return c==' ' || c=='\r' || c=='\n';});
        CHECK(visible=="HH");
        for(int y=0;y<16;++y)for(int x=8;x<24;++x) {
            unsigned char expected=(x>=15 && x<17 && y>=7 && y<9)?0:255;
            const auto *p=rgb+3*(y*96+x);
            CHECK(p[0]==expected && p[1]==expected && p[2]==expected);
        }
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    quantapdf_drop_output(out);
    return EXIT_SUCCESS;
}

int native_redaction_graphics(const std::string& path)
{
    // A shared image is painted twice. Erase a single texel on the first
    // placement, remove a triangle and cut a hole in its red background.
    auto base=native_form_fixture::simple("1 0 0 rg 0 0 12 8 re f "
        "0 0 1 rg 2 5 m 3 8 l 4 5 l h f "
        "q 6 0 0 4 0 0 cm /I Do Q q 6 0 0 4 6 0 cm /I Do Q","");
    auto pdf=QPDF::create();
    pdf->processMemoryFile("graphics",base.data(),base.size());
    const std::string samples="ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    auto im=native_form_fixture::stream(*pdf,samples.substr(0,18),
        "<< /Subtype /Image /Width 3 /Height 2 /BitsPerComponent 8 /ColorSpace /DeviceRGB >>");
    auto resources=pdf->getAllPages().at(0).getKey("/Resources");
    resources.getKey("/XObject").replaceKey("/I",im);
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,native_form_fixture::write(*pdf),&edit)==EXIT_SUCCESS);
    quantapdf_pdf_redaction masks[]={{0,{2.25,4.25,3.75,5.75}},{0,{2,0,4,3}}};
    quantapdf_output *out=nullptr;
    OK(quantapdf_pdf_edit_export_redacted(edit,masks,2,&out));
    quantapdf_drop_pdf_edit(edit);
    const unsigned char *bytes=nullptr;size_t size=0;
    OK(quantapdf_output_data(out,&bytes,&size));
    auto clean=QPDF::create();
    clean->processMemoryFile("redacted graphics",reinterpret_cast<const char*>(bytes),size);
    auto objects=clean->getAllPages().at(0).getKey("/Resources").getKey("/XObject");
    CHECK(objects.getKeys().size()==2);
    for(int i=1;i<=2;++i) {
        auto image=objects.getKey("/Im"+std::to_string(i));
        auto rgb=image.getStreamData();
        auto expected=samples.substr(0,18);
        if(i==1)expected.replace(3,3,3,'\0');
        CHECK(std::string(reinterpret_cast<const char*>(rgb->getBuffer()),rgb->getSize())==expected);
    }
    CHECK(open_edit(path,std::string(reinterpret_cast<const char*>(bytes),size),&edit)==EXIT_SUCCESS);
    quantapdf_drop_output(out);
    size_t count=0;
    quantapdf_page_object_kind kinds[5]{};
    OK(quantapdf_pdf_edit_page_objects(edit,0,kinds,5,&count));
    CHECK(count==5 && kinds[0]==QUANTAPDF_PAGE_OBJECT_PATH &&
          kinds[1]==QUANTAPDF_PAGE_OBJECT_IMAGE && kinds[2]==QUANTAPDF_PAGE_OBJECT_IMAGE);
    // Removing the two marker paths cannot reveal the original content.
    OK(quantapdf_pdf_edit_object_delete(edit,0,4));
    OK(quantapdf_pdf_edit_object_delete(edit,0,3));
    OK(quantapdf_pdf_edit_snapshot(edit,&out));
    CHECK(inspect(path,out,1,[](quantapdf_page*,int,const unsigned char *rgb,size_t n) {
        CHECK(n==12*8*3);
        auto pixel=[&](int x,int y) {
            const auto p=rgb+3*(12*y+x);
            return p[0]*65536u+p[1]*256u+p[2];
        };
        CHECK(pixel(3,1)==0xffffff && pixel(1,1)==0xff0000);
        CHECK(pixel(2,4)==0 && pixel(8,4)==0x444546);
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    quantapdf_drop_output(out);
    OK(quantapdf_pdf_edit_export_redacted(edit,masks,2,&out));
    quantapdf_drop_output(out);
    quantapdf_drop_pdf_edit(edit);
    return EXIT_SUCCESS;
}

int redaction_alpha_image(const std::string& path)
{
    auto base=native_form_fixture::simple("q 12 0 0 8 0 0 cm /I Do Q","");
    auto pdf=QPDF::create();
    pdf->processMemoryFile("alpha image",base.data(),base.size());
    auto image=native_form_fixture::stream(*pdf,"ABCDEFGHI",
        "<< /Subtype /Image /Width 3 /Height 1 /ColorSpace /DeviceRGB /BitsPerComponent 8 >>");
    image.getDict().replaceKey("/SMask",native_form_fixture::stream(*pdf,std::string("\0\x80\xff",3),
        "<< /Subtype /Image /Width 3 /Height 1 /ColorSpace /DeviceGray /BitsPerComponent 8 >>"));
    pdf->getAllPages().at(0).getKey("/Resources").getKey("/XObject").replaceKey("/I",image);
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,native_form_fixture::write(*pdf),&edit)==EXIT_SUCCESS);
    quantapdf_pdf_redaction mask{0,{9,3,10,4}};
    quantapdf_output *out=nullptr;
    OK(quantapdf_pdf_edit_export_redacted(edit,&mask,1,&out));
    quantapdf_drop_pdf_edit(edit);
    const unsigned char *data=nullptr;size_t size=0;
    OK(quantapdf_output_data(out,&data,&size));
    auto clean=QPDF::create();
    clean->processMemoryFile("masked image",reinterpret_cast<const char*>(data),size);
    auto im=clean->getAllPages().at(0).getKey("/Resources").getKey("/XObject").getKey("/Im1");
    auto samples=[](QPDFObjectHandle stream) {
        auto raw=stream.getStreamData();
        return std::string(reinterpret_cast<const char*>(raw->getBuffer()),raw->getSize());
    };
    // The first texel was transparent, the last barely intersected the mask.
    // Neither may contain recoverable color. Keep the middle texel intact.
    CHECK(samples(im)==std::string("\0\0\0DEF\0\0\0",9));
    CHECK(samples(im.getDict().getKey("/SMask"))==std::string("\0\x80\0",3));
    quantapdf_drop_output(out);
    return EXIT_SUCCESS;
}

int native_redaction_clips(const std::string& path)
{
    auto base=native_form_fixture::simple("/Tile Do","1 0 0 rg 0 0 12 8 re f",
        "/BBox [0 0 4 4]",3);
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,base,&edit)==EXIT_SUCCESS);
    const quantapdf_pdf_redaction regions[]={{0,{1,4,3,6}},{0,{2,5,4,7}}};
    quantapdf_output *out=nullptr;
    OK(quantapdf_pdf_edit_export_redacted(edit,regions,2,&out));
    quantapdf_drop_pdf_edit(edit);
    CHECK(inspect(path,out,1,[](quantapdf_page*,int,const unsigned char *rgb,size_t n) {
        CHECK(n==12*8*3);
        for(int y=0;y<8;++y)for(int x=0;x<12;++x) {
            const auto *p=rgb+3*(12*y+x);
            bool covered=(x>=1 && x<3 && y>=4 && y<6) || (x>=2 && x<4 && y>=5 && y<7);
            bool inside=x<4 && y>=4;
            CHECK(p[0]==(covered?0:255) && p[1]==(inside?0:255) && p[2]==p[1]);
        }
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    quantapdf_drop_output(out);
    return EXIT_SUCCESS;
}

int redaction_forms(const std::string& path)
{
    auto fixture=[](const char *name) {
        std::ifstream in(std::filesystem::path(__FILE__).parent_path().parent_path()/
                         "fixtures"/name,std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in),{});
    };
    const auto plain=native_form_fixture::simple("0 0 6 6 re f","");
    auto special=[&](bool needs_rendering,bool xfa) {
        auto pdf=QPDF::create();
        pdf->processMemoryFile("catalog",plain.data(),plain.size());
        if(needs_rendering)pdf->getRoot().replaceKey("/NeedsRendering",Obj::newBool(true));
        if(xfa) {
            auto form=Obj::parse("<< /Fields [] >>");
            form.replaceKey("/XFA",pdf->newStream("<xdp:xdp/>"));
            pdf->getRoot().replaceKey("/AcroForm",form);
        }
        if(!needs_rendering && !xfa) {
            auto page=pdf->getAllPages().front();
            page.replaceKey("/Annots",Obj::newArray());
        }
        return native_form_fixture::write(*pdf);
    };
    auto check_export=[&](const std::string& source,bool supported,bool widgets=false) {
        quantapdf_pdf_edit *edit=nullptr;
        CHECK(open_edit(path,source,&edit)==EXIT_SUCCESS);
        quantapdf_output *before=nullptr,*after=nullptr;
        OK(quantapdf_pdf_edit_snapshot(edit,&before));
        quantapdf_pdf_redaction mask{0,widgets?quantapdf_rect{55,75,85,95}:quantapdf_rect{0,0,1,1}};
        for(bool raster:{false,true}) {
            quantapdf_output *out=nullptr;
            auto status=raster?quantapdf_pdf_edit_export_redacted_raster(edit,&mask,1,72,&out):
                               quantapdf_pdf_edit_export_redacted(edit,&mask,1,&out);
            if(!supported) {
                CHECK(status==QUANTAPDF_ERROR_UNSUPPORTED && !out);
                continue;
            }
            OK(status);
            const unsigned char *data=nullptr;size_t size=0;
            OK(quantapdf_output_data(out,&data,&size));
            auto result=QPDF::create();
            result->processMemoryFile("export",reinterpret_cast<const char*>(data),size);
            CHECK(result->getRoot().getKey("/AcroForm").isNull());
            CHECK(result->getAllPages().front().getKey("/Annots").isNull());
            if(widgets)CHECK(inspect(path,out,1,[](quantapdf_page*,int,const unsigned char *rgb,size_t n) {
                CHECK(n==300*300*3);
                auto pixel=[&](int x) {
                    auto p=rgb+3*(300*80+x);
                    return p[0]*65536+p[1]*256+p[2];
                };
                CHECK(pixel(60)==0 && pixel(110)==255 && pixel(180)==0xff0000);
                return EXIT_SUCCESS;
            })==EXIT_SUCCESS);
            quantapdf_drop_output(out);
        }
        OK(quantapdf_pdf_edit_snapshot(edit,&after));
        const unsigned char *a=nullptr,*b=nullptr;size_t n=0,m=0;
        OK(quantapdf_output_data(before,&a,&n));
        OK(quantapdf_output_data(after,&b,&m));
        CHECK(n==m && std::equal(a,a+n,b));
        quantapdf_drop_output(before);quantapdf_drop_output(after);
        quantapdf_drop_pdf_edit(edit);
        return EXIT_SUCCESS;
    };
    CHECK(check_export(special(false,false),true)==EXIT_SUCCESS);
    CHECK(check_export(special(true,false),false)==EXIT_SUCCESS);
    CHECK(check_export(special(false,true),false)==EXIT_SUCCESS);
    CHECK(check_export(special(true,true),false)==EXIT_SUCCESS);
    CHECK(check_export(fixture("flatten-multi-widget.pdf"),true,true)==EXIT_SUCCESS);
    CHECK(check_export(fixture("flatten-noop-neutral-link.pdf"),true)==EXIT_SUCCESS);
    CHECK(check_export(fixture("flatten-policy-needappearances-true.pdf"),false)==EXIT_SUCCESS);
    CHECK(check_export(fixture("flatten-policy-xfa.pdf"),false)==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

int verify_mask_resource(const std::string& path,const std::string& source)
{
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,source,&edit)==EXIT_SUCCESS);
    const quantapdf_pdf_redaction mask{0,{5,0,7,4}};
    quantapdf_output *out=nullptr;
    OK(quantapdf_pdf_edit_export_redacted(edit,&mask,1,&out));
    quantapdf_drop_pdf_edit(edit);
    const unsigned char *data=nullptr;size_t size=0;
    OK(quantapdf_output_data(out,&data,&size));
    auto pdf=QPDF::create();
    pdf->processMemoryFile("sanitized mask",reinterpret_cast<const char*>(data),size);
    auto page=pdf->getAllPages().at(0);
    auto states=page.getKey("/Resources").getKey("/ExtGState");
    CHECK(states.getKeys().size()==1);
    auto name=*states.getKeys().begin();
    CHECK(states.getKey(name).getKey("/SMask").getKey("/G").isStream());
    page.replaceKey("/Contents",pdf->newStream(name+" gs 0 0 12 4 re f"));
    CHECK(open_edit(path,native_form_fixture::write(*pdf),&edit)==EXIT_SUCCESS);
    pdf.reset();
    quantapdf_drop_output(out);
    OK(quantapdf_pdf_edit_snapshot(edit,&out));
    quantapdf_drop_pdf_edit(edit);
    CHECK(inspect(path,out,1,[](quantapdf_page*,int,const unsigned char *rgb,size_t n) {
        CHECK(n==12*4*3);
        for(int y=0;y<4;++y)for(int x=0;x<12;++x) {
            int gray=rgb[3*(12*y+x)];
            if(x==5 || x==6)CHECK(gray==255);
            else if(x<4)CHECK(gray==127 || gray==128);
            else if(x>=8)CHECK(gray==191);
            else CHECK(gray==96);
        }
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    quantapdf_drop_output(out);
    return EXIT_SUCCESS;
}

int redaction_paints(const std::string& path)
{
    auto verify=[&](const std::string& bytes,quantapdf_rect box,auto check) {
        quantapdf_pdf_edit *edit=nullptr;
        CHECK(open_edit(path,bytes,&edit)==EXIT_SUCCESS);
        quantapdf_pdf_redaction mask{0,box};
        quantapdf_output *out=nullptr;
        OK(quantapdf_pdf_edit_export_redacted(edit,&mask,1,&out));
        quantapdf_drop_pdf_edit(edit);
        const unsigned char *data=nullptr;size_t size=0;
        OK(quantapdf_output_data(out,&data,&size));
        CHECK(open_edit(path,std::string(reinterpret_cast<const char*>(data),size),&edit)==EXIT_SUCCESS);
        quantapdf_drop_output(out);
        size_t count=0;
        OK(quantapdf_pdf_edit_page_objects(edit,0,nullptr,0,&count));
        CHECK(count>=1);
        OK(quantapdf_pdf_edit_object_delete(edit,0,count-1));
        OK(quantapdf_pdf_edit_snapshot(edit,&out));
        quantapdf_drop_pdf_edit(edit);
        CHECK(inspect(path,out,1,check)==EXIT_SUCCESS);
        quantapdf_drop_output(out);
        return EXIT_SUCCESS;
    };
    for(const auto& program:{"0 0 m 12 0 l 6 8 l h f","0 0 m 0 8 12 8 12 0 c h f",
                             "2 w 0 4 m 12 4 l S","2 w 1 J [3 1] 0 d 0 4 m 12 4 l S"}) {
        CHECK(verify(native_form_fixture::simple(program,""),{5,2,7,6},
            [](quantapdf_page*,int,const unsigned char *rgb,size_t n) {
                CHECK(n==12*8*3);
                for(int y=2;y<6;++y)for(int x=5;x<7;++x)
                    CHECK(rgb[3*(12*y+x)]==255);
                CHECK(rgb[3*(12*4+4)]==0 && rgb[3*(12*4+7)]<255);
                return EXIT_SUCCESS;
            })==EXIT_SUCCESS);
    }
    auto alpha=native_graphics_fixture::create_alpha_group(
        "q /Half gs 0 0 6 4 re f Q q /Zero gs 6 0 6 4 re f Q "
        "q /Alpha gs 0 0 12 4 re f Q","8 0 2 4 re f",
        "<< /Type /XObject /Subtype /Form /BBox [0 0 12 4] /Group << /S /Transparency /I true >> >>");
    CHECK(verify(alpha.bytes,{2,0,4,4},[](quantapdf_page*,int,const unsigned char *rgb,size_t n) {
        CHECK(n==12*4*3);
        CHECK(rgb[3]>=127 && rgb[3]<=128 && rgb[9]==255 && rgb[21]==255 && rgb[24]==0);
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    // Default text knockout paints overlapping glyphs at half opacity once.
    auto text=native_cjk::original(native_cjk::encoding,
        "/Half gs BT /F 16 Tf [<48> 500 <48> -497 <48>] TJ ET "
        "/Zero gs BT /F 16 Tf 28 0 Td <8140> Tj ET",
        native_cjk::unicode_map,false,"",true);
    auto pdf=QPDF::create();
    pdf->processMemoryFile("alpha text",text.data(),text.size());
    pdf->getAllPages().at(0).getKey("/Resources").replaceKey("/ExtGState",
        QPDFObjectHandle::parse("<< /Half << /ca 0.5 >> /Zero << /ca 0 >> >>"));
    CHECK(verify(native_form_fixture::write(*pdf),{40,0,50,16},
        [](quantapdf_page* page,int,const unsigned char *rgb,size_t n) {
            CHECK(n==96*16*3 && rgb[3*(4*96+1)]>=127 && rgb[3*(4*96+1)]<=128);
            CHECK(rgb[3*(4*96+17)]>=127 && rgb[3*(4*96+17)]<=128);
            char *text=nullptr;size_t length=0;
            OK(quantapdf_extract_text(page,&text,&length));
            std::string visible(text,length);quantapdf_free(text);
            std::erase_if(visible,[](char c){return c==' ' || c=='\r' || c=='\n';});
            CHECK(visible=="HHH");
            return EXIT_SUCCESS;
        })==EXIT_SUCCESS);
    auto blend=native_graphics_fixture::create_alpha_group(
        "1 0 0 rg 0 0 12 4 re f /Multiply gs 0 0 1 rg 0 0 6 4 re f","0 0 1 1 re f");
    CHECK(verify(blend.bytes,{2,0,4,4},[](quantapdf_page*,int,const unsigned char *rgb,size_t n) {
        CHECK(n==12*4*3 && rgb[3]==0 && rgb[4]==0 && rgb[5]==0);
        CHECK(rgb[9]==255 && rgb[10]==255 && rgb[11]==255 && rgb[24]==255 && rgb[25]==0);
        return EXIT_SUCCESS;
    })==EXIT_SUCCESS);
    // Compare the original native pixels with the output after deleting
    // the marker. The cuts have integer edges so no pixel straddles them.
    auto compare=[&](const std::string& bytes,quantapdf_rect box) {
        quantapdf_pdf_edit *edit=nullptr;
        CHECK(open_edit(path,bytes,&edit)==EXIT_SUCCESS);
        quantapdf_output *snapshot=nullptr;
        OK(quantapdf_pdf_edit_snapshot(edit,&snapshot));
        quantapdf_drop_pdf_edit(edit);
        std::vector<unsigned char> expected;
        CHECK(inspect(path,snapshot,1,[&](quantapdf_page*,int,const unsigned char *rgb,size_t n) {
            CHECK(n==12*4*3 || n==12*8*3);
            expected.assign(rgb,rgb+n);
            return EXIT_SUCCESS;
        })==EXIT_SUCCESS);
        quantapdf_drop_output(snapshot);
        bool removed=false;
        for(int y=int(box.y0);y<box.y1;++y)for(int x=int(box.x0);x<box.x1;++x) {
            auto pixel=expected.data()+3*(12*y+x);
            removed|=pixel[0]!=255;
            std::fill_n(pixel,3,255);
        }
        CHECK(removed && std::any_of(expected.begin(),expected.end(),[](auto x){return x!=255;}));
        return verify(bytes,box,[&](quantapdf_page*,int,const unsigned char *rgb,size_t n) {
            CHECK(n==expected.size() && std::equal(expected.begin(),expected.end(),rgb));
            return EXIT_SUCCESS;
        });
    };
    for(auto program:{"0 0 m 6 8 l 12 0 l h W n 0 0 12 8 re f",
                      "0 0 12 8 re 3 2 6 4 re W* n 0 0 12 8 re f",
                      "q 0 0 2 8 re W n 0 0 12 8 re f Q 0 0 m 6 8 l 12 0 l h W n 0 0 12 8 re f",
                      "1 1 10 6 re W n 0 0 m 0 8 12 8 12 0 c h W n 0 0 12 8 re f"})
        CHECK(compare(native_form_fixture::simple(program,""),{5,1,7,8})==EXIT_SUCCESS);
    std::string chain;
    for(int i=0;i<12;++i)chain+="0 0 m 6 8 l 12 0 l h W n ";
    CHECK(compare(native_form_fixture::simple(chain+"0 0 12 8 re f",""),{5,1,7,8})==EXIT_SUCCESS);
    // After flattening, one intersection plus 1023 leaves fits the
    // existing Composer visit budget. One extra leaf must fail atomically.
    for(int i=12;i<1023;++i)chain+="0 0 m 6 8 l 12 0 l h W n ";
    for(bool over:{false,true}) {
        if(over)chain+="0 0 m 6 8 l 12 0 l h W n ";
        quantapdf_pdf_edit *edit=nullptr;
        CHECK(open_edit(path,native_form_fixture::simple(chain+"0 0 12 8 re f",""),&edit)==EXIT_SUCCESS);
        const quantapdf_pdf_redaction region{0,{5,1,7,8}};
        quantapdf_output *out=nullptr;
        auto status=quantapdf_pdf_edit_export_redacted(edit,&region,1,&out);
        CHECK(status==(over?QUANTAPDF_ERROR_UNSUPPORTED:QUANTAPDF_OK));
        CHECK((out==nullptr)==over);
        quantapdf_drop_output(out);
        quantapdf_drop_pdf_edit(edit);
    }
    using namespace native_graphics_fixture;
    const char* form="<< /Subtype /Form /BBox [0 0 12 4] /Group << /S /Transparency /I true >> >>";
    const char* paint="/Alpha gs 0 0 12 4 re f";
    auto layered=create_alpha_group(paint,
        "/Half gs 0 0 8 4 re f /Quarter gs 4 0 8 4 re f 5 1 2 2 re f",form);
    CHECK(compare(layered.bytes,{5,0,7,4})==EXIT_SUCCESS);
    CHECK(compare(create_alpha_group(paint,
        "0 0 m 6 4 l 12 0 l h f",form).bytes,{5,1,7,4})==EXIT_SUCCESS);
    CHECK(compare(create_alpha_group("0 0 m 6 4 l 12 0 l h W n /Alpha gs 0 0 12 4 re f",
        "/Half gs 0 0 12 4 re f",form).bytes,{5,1,7,4})==EXIT_SUCCESS);
    CHECK(compare(create_alpha_group(paint,stitched_luminosity_fills,
        luminosity_form("/DeviceGray").c_str(),stitched_luminosity_mask).bytes,{2,1,4,4})==EXIT_SUCCESS);
    CHECK(compare(create_alpha_group(paint,"/Half gs 0 0 2 3 re f /Zero gs 3 0 -1.5 3 re f*",
        alpha_knockout_form).bytes,{1,2,2,4})==EXIT_SUCCESS);
    // Reuse only the exported soft mask on a new, uncut black rectangle.
    // This isolates its geometry from both the cut paint and the marker.
    CHECK(verify_mask_resource(path,layered.bytes)==EXIT_SUCCESS);
    auto table=create_alpha_group(paint,sampled_stitch_fills,luminosity_form("/DeviceGray").c_str(),
        sampled_stitch_mask,false,sampled_stitch_tables());
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,table.bytes,&edit)==EXIT_SUCCESS);
    const quantapdf_pdf_redaction region{0,{2,1,4,4}};
    quantapdf_output *out=nullptr;
    CHECK(quantapdf_pdf_edit_export_redacted(edit,&region,1,&out)==QUANTAPDF_ERROR_UNSUPPORTED && !out);
    quantapdf_drop_pdf_edit(edit);
    return EXIT_SUCCESS;
}

int native_redaction_failures(const std::string& path)
{
    struct test_case {const char *program;bool clipped;};
    for(auto [program,clipped]:{test_case{"0 0 m 1 4 l 5 0 l h 0 w S",false},
                                 test_case{"0 0 m 1 4 l 5 0 l h W n 0 0 5 5 re 0 w S",true}}) {
        auto base=paragraph_pages();
        auto pdf=QPDF::create();
        pdf->processMemoryFile("failure",base.data(),base.size());
        auto last=pdf->getAllPages().at(1);
        last.replaceKey("/Contents",pdf->newStream(program));
        quantapdf_pdf_edit *edit=nullptr;
        CHECK(open_edit(path,native_form_fixture::write(*pdf),&edit)==EXIT_SUCCESS);
        quantapdf_pdf_redaction mask{1,{1,77,2,80}};
        quantapdf_output *snapshot=nullptr;
        OK(quantapdf_pdf_edit_snapshot(edit,&snapshot));
        quantapdf_output *out=snapshot;
        CHECK(quantapdf_pdf_edit_export_redacted(edit,&mask,1,&out)==QUANTAPDF_ERROR_UNSUPPORTED);
        CHECK(!out);
        if(clipped) {
            // The clipped page still has to be rebuilt when the only
            // requested redaction is on another page.
            quantapdf_pdf_redaction first{0,{0,0,16,16}};
            CHECK(quantapdf_pdf_edit_export_redacted(edit,&first,1,&out)==QUANTAPDF_ERROR_UNSUPPORTED);
            CHECK(!out);
        }
        mask.bounds.x0=NAN;
        CHECK(quantapdf_pdf_edit_export_redacted(edit,&mask,1,&out)==QUANTAPDF_ERROR_ARGUMENT && !out);
        CHECK(quantapdf_pdf_edit_export_redacted(edit,&mask,1025,&out)==QUANTAPDF_ERROR_UNSUPPORTED && !out);
        OK(quantapdf_pdf_edit_snapshot(edit,&out));
        const unsigned char *a=nullptr,*b=nullptr;size_t n=0,m=0;
        OK(quantapdf_output_data(snapshot,&a,&n));
        OK(quantapdf_output_data(out,&b,&m));
        CHECK(n==m && std::equal(a,a+n,b));
        quantapdf_drop_output(snapshot);
        quantapdf_drop_output(out);
        quantapdf_drop_pdf_edit(edit);
    }
    return EXIT_SUCCESS;
}

int path_boundaries(const std::string& path)
{
    using Path=quantapdf_page_object_path;
    quantapdf_pdf_edit *edit=nullptr;
    CHECK(open_edit(path,native_form_fixture::simple(
        "/Tile Do","0 0 2 2 re f","/BBox [0 0 4 4]",32),&edit)==EXIT_SUCCESS);
    Path leaf{};
    OK(quantapdf_pdf_edit_hit_test_path(edit,0,{1,7},72,&leaf));
    CHECK(leaf.depth==QUANTAPDF_PAGE_OBJECT_PATH_CAPACITY);
    quantapdf_composer *replacement=nullptr;
    CHECK(patch(&replacement,false)==EXIT_SUCCESS);
    CHECK(quantapdf_pdf_edit_path_replace(edit,0,&leaf,{0,4},replacement)==QUANTAPDF_ERROR_UNSUPPORTED);
    quantapdf_drop_composer(replacement);
    OK(quantapdf_pdf_edit_path_move(edit,0,&leaf,{2,0}));
    CHECK(hit(edit,1,7,SIZE_MAX)==EXIT_SUCCESS);
    CHECK(hit(edit,3,7,0)==EXIT_SUCCESS);
    Path invalid{};
    CHECK(quantapdf_pdf_edit_path_delete(edit,0,&invalid)==QUANTAPDF_ERROR_ARGUMENT);
    invalid.depth=QUANTAPDF_PAGE_OBJECT_PATH_CAPACITY+1u;
    CHECK(quantapdf_pdf_edit_path_move(edit,0,&invalid,{0,0})==QUANTAPDF_ERROR_ARGUMENT);
    CHECK(quantapdf_pdf_edit_hit_test_path(edit,0,{0,0},0,&leaf)==QUANTAPDF_ERROR_ARGUMENT && leaf.depth==0);
    quantapdf_drop_pdf_edit(edit);
    // A resource-less child resolves names against the page. Following
    // that name again would select an ancestor stream in this example.
    CHECK(open_edit(path,native_form_fixture::simple("/Tile Do","/Tile Do"),&edit)==EXIT_SUCCESS);
    Path loop{3,{0,0,0}};
    CHECK(quantapdf_pdf_edit_path_delete(edit,0,&loop)==QUANTAPDF_ERROR_FORMAT);
    size_t count=0;
    OK(quantapdf_pdf_edit_page_objects(edit,0,nullptr,0,&count));
    CHECK(count==1);
    quantapdf_drop_pdf_edit(edit);
    CHECK(open_edit(path,native_form_fixture::simple(
        "/Tile Do","0 0 2 2 re f","/BBox [0 0 4 4] /StructParents 1"),&edit)==EXIT_SUCCESS);
    Path tagged{2,{0,0}};
    CHECK(quantapdf_pdf_edit_path_delete(edit,0,&tagged)==QUANTAPDF_ERROR_UNSUPPORTED);
    quantapdf_drop_pdf_edit(edit);
    return EXIT_SUCCESS;
}

int rejected_changes(const std::string& path)
{
    quantapdf_pdf_edit *edit=nullptr;
    auto bytes=native_form_fixture::simple(
        "q 0 0 0 0 0 0 cm /Tile Do Q /Span BMC /Tile Do EMC "
        "q 0 0 4 4 re W f Q 0 0 2 2 re 1 0 0 rg f BT 7 Tr (a) Tj ET","");
    CHECK(open_edit(path,bytes,&edit)==EXIT_SUCCESS);
    size_t count=42;
    CHECK(quantapdf_pdf_edit_page_objects(edit,0,nullptr,1,&count)==QUANTAPDF_ERROR_ARGUMENT && !count);
    CHECK(quantapdf_pdf_edit_object_move(edit,0,0,{2,2})==QUANTAPDF_ERROR_UNSUPPORTED);
    for(size_t i=1;i<5;++i)
        CHECK(quantapdf_pdf_edit_object_delete(edit,0,i)==QUANTAPDF_ERROR_UNSUPPORTED);
    quantapdf_composer *empty=nullptr;
    OK(quantapdf_composer_create(nullptr,&empty));
    CHECK(quantapdf_pdf_edit_object_replace(edit,0,0,{0,0},empty)==QUANTAPDF_ERROR_ARGUMENT);
    quantapdf_drop_composer(empty);
    OK(quantapdf_pdf_edit_page_objects(edit,0,nullptr,0,&count));
    CHECK(count==5);
    quantapdf_drop_pdf_edit(edit);
    CHECK(open_edit(path,native_form_fixture::simple("0 0 1 1 re f",""),&edit)==EXIT_SUCCESS);
    OK(quantapdf_pdf_edit_object_delete(edit,0,0));
    OK(quantapdf_pdf_edit_page_objects(edit,0,nullptr,0,&count));
    CHECK(!count);
    CHECK(hit(edit,0,0,SIZE_MAX)==EXIT_SUCCESS);
    quantapdf_drop_pdf_edit(edit);
    CHECK(open_edit(path,native_form_fixture::simple("0 0 1 1 re f q",""),&edit)==EXIT_SUCCESS);
    quantapdf_page_object_kind item=QUANTAPDF_PAGE_OBJECT_IMAGE;
    count=42;
    CHECK(quantapdf_pdf_edit_page_objects(edit,0,&item,1,&count)==QUANTAPDF_ERROR_FORMAT);
    CHECK(!count && item==QUANTAPDF_PAGE_OBJECT_IMAGE);
    size_t index=42;
    CHECK(quantapdf_pdf_edit_hit_test(edit,0,{0,7},72,&index)==QUANTAPDF_ERROR_FORMAT && index==SIZE_MAX);
    CHECK(quantapdf_pdf_edit_object_delete(edit,0,0)==QUANTAPDF_ERROR_FORMAT);
    quantapdf_drop_pdf_edit(edit);
    return EXIT_SUCCESS;
}
}

int content_edit_cases(const std::string& path)
{
    CHECK(image_and_path(path)==EXIT_SUCCESS);
    CHECK(replace_text(path)==EXIT_SUCCESS);
    CHECK(rotated_page(path)==EXIT_SUCCESS);
    CHECK(pick_layers(path)==EXIT_SUCCESS);
    CHECK(nested_forms(path)==EXIT_SUCCESS);
    CHECK(nested_text(path)==EXIT_SUCCESS);
    CHECK(reflow_text(path)==EXIT_SUCCESS);
    CHECK(reflow_forms(path)==EXIT_SUCCESS);
    CHECK(paragraph_edits(path)==EXIT_SUCCESS);
    CHECK(native_redaction_text(path)==EXIT_SUCCESS);
    CHECK(native_redaction_graphics(path)==EXIT_SUCCESS);
    CHECK(redaction_alpha_image(path)==EXIT_SUCCESS);
    CHECK(native_redaction_clips(path)==EXIT_SUCCESS);
    CHECK(redaction_forms(path)==EXIT_SUCCESS);
    CHECK(redaction_paints(path)==EXIT_SUCCESS);
    CHECK(native_redaction_failures(path)==EXIT_SUCCESS);
    CHECK(path_boundaries(path)==EXIT_SUCCESS);
    CHECK(rejected_changes(path)==EXIT_SUCCESS);
    return EXIT_SUCCESS;
}

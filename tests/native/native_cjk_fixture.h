#ifndef QUANTAPDF_NATIVE_CJK_FIXTURE_H
#define QUANTAPDF_NATIVE_CJK_FIXTURE_H

#include "native_ttf_fixture.h"
#include "native_form_fixture.h"

namespace native_cjk {
using Obj=QPDFObjectHandle;

inline const std::string spaces=
    "5 begincodespacerange <01> <7f> <0020> <0020> <8140> <8241> "
    "<f08040> <f08040> <fffffffe> <ffffffff> endcodespacerange ";
inline const std::string encoding=spaces+
    "4 begincidchar <48> 6 <20> 7 <0020> 9 <f08040> 11 endcidchar "
    "2 begincidrange <8140> <8141> 9 <fffffffe> <ffffffff> 11 endcidrange ";
inline const std::string unicode_map=spaces+
    "4 beginbfchar <48> <0048> <20> <0020> <0020> <4e2d> <f08040> <4e00> endbfchar "
    "2 beginbfrange <8140> <8141> [<4e2d> <56fd>] <fffffffe> <ffffffff> <4e00> endbfrange ";
inline const std::string show="BT /F 16 Tf 2 Tw [<48200020> -125 <8141> 125 <f08040ffffffff>] TJ ET";

inline Obj cmap(QPDF& pdf,const std::string& sections,bool unicode,std::string name={})
{
    const std::string info="<< /Registry (Quanta) /Ordering (Grid) /Supplement 0 >>";
    if(name.empty())name=unicode?"/Grid-UCS":"/Grid-H";
    auto stream=pdf.newStream("/CIDInit /ProcSet findresource begin 12 dict begin begincmap "
        "/CIDSystemInfo "+info+" def /CMapName "+name+" def /CMapType "+(unicode?"2":"1")+
        " def /WMode 0 def "+sections+" endcmap CMapName currentdict /CMap defineresource pop end end");
    if(!unicode) {
        auto dict=stream.getDict();
        dict.replaceKey("/Type",Obj::newName("/CMap"));
        dict.replaceKey("/CMapName",Obj::newName(name));
        dict.replaceKey("/CIDSystemInfo",Obj::parse(info));
        dict.replaceKey("/WMode",Obj::newInteger(0));
    }
    return stream;
}

inline std::string composite(const std::string& text,bool form,auto configure,bool editable=false)
{
    const auto path=std::filesystem::path(__FILE__).parent_path().parent_path()/
                    "fixtures"/"fonts"/(editable?"QuantaGridEdit.ttf":"QuantaGrid.ttf");
    std::ifstream file(path,std::ios::binary);
    const std::string ttf{std::istreambuf_iterator<char>(file),{}};
    const auto bytes=native_pdf_font_program(ttf);
    auto pdf=QPDF::create();
    const auto base=native_form_fixture::simple(form?"/Tile Do":text,form?text:"",
        "/BBox [0 0 96 16] /Resources << >>");
    pdf->processMemoryFile("Embedded CMap",base.data(),base.size());
    auto page=pdf->getAllPages().front();
    page.replaceKey("/MediaBox",Obj::parse("[0 0 96 16]"));
    auto resources=page.getKey("/Resources");
    if(form)resources=resources.getKey("/XObject").getKey("/Tile").getDict().getKey("/Resources");
    auto desc=pdf->makeIndirectObject(Obj::parse("<< /Type /FontDescriptor /FontName /QuantaGrid-Regular "
        "/Flags 4 /FontBBox [0 0 1000 1000] /ItalicAngle 0 /Ascent 1000 /Descent 0 /CapHeight 875 /StemV 90 >>"));
    auto program=pdf->newStream(bytes);
    program.getDict().replaceKey("/Length1",Obj::newInteger(static_cast<long long>(bytes.size())));
    desc.replaceKey("/FontFile2",program);
    auto cid=pdf->makeIndirectObject(Obj::parse("<< /Type /Font /Subtype /CIDFontType2 "
        "/BaseFont /QuantaGrid-Regular /CIDSystemInfo << /Registry (Quanta) /Ordering (Grid) /Supplement 0 >> "
        "/DW 0 /W [0 [1000] 6 [500 250 1500] 9 12 1000] >>"));
    cid.replaceKey("/FontDescriptor",desc);
    std::string glyphs(26,'\0');
    // CIDs 8 and 9 both draw 中 but have distinct PDF advances.
    glyphs[13]=4;glyphs[15]=2;glyphs[17]=3;glyphs[19]=3;glyphs[21]=1;glyphs[23]=5;glyphs[25]=6;
    cid.replaceKey("/CIDToGIDMap",pdf->newStream(glyphs));
    auto font=pdf->makeIndirectObject(Obj::parse(
        "<< /Type /Font /Subtype /Type0 /BaseFont /QuantaGrid-Regular-Grid-H >>"));
    font.replaceKey("/DescendantFonts",Obj::newArray({cid}));
    configure(*pdf,font);
    auto fonts=Obj::newDictionary();
    fonts.replaceKey("/F",font);
    resources.replaceKey("/Font",fonts);
    return native_form_fixture::write(*pdf);
}

inline std::string original(const std::string& codes=encoding,const std::string& text=show,
    const std::string& unicode=unicode_map,bool form=false,const std::string& extra="",bool editable=false)
{
    return composite(text,form,[&](QPDF& pdf,Obj font) {
        auto map=cmap(pdf,codes,false);
        auto dict=Obj::parse("<< "+extra+" >>");
        for(const auto& key:dict.getKeys())map.getDict().replaceKey(key,dict.getKey(key));
        font.replaceKey("/Encoding",map);
        if(!unicode.empty())font.replaceKey("/ToUnicode",cmap(pdf,unicode,true));
    },editable);
}

inline Obj derived(QPDF& pdf,Obj parent,const std::string& delta,bool unicode,std::string name={})
{
    auto child=cmap(pdf,delta,unicode,name);
    child.getDict().replaceKey("/UseCMap",parent);
    return child;
}

inline std::string inherited(bool form,const std::string& text=show)
{
    return composite(text,form,[](QPDF& pdf,Obj font) {
        // Inherit the space, H, 一 and 丁. Fix the advance of 中 in the
        // middle map, then override just the last CID in a range for 国.
        auto base=cmap(pdf,spaces+
            "4 begincidchar <48> 6 <20> 7 <0020> 8 <f08040> 11 endcidchar "
            "2 begincidrange <8140> <8141> 8 <fffffffe> <ffffffff> 11 endcidrange",false,"/Base-H");
        auto middle=derived(pdf,base,"/Base-H usecmap 1 begincidchar <0020> 9 endcidchar",false,"/Mid-H");
        font.replaceKey("/Encoding",derived(pdf,middle,"1 begincidchar <8141> 10 endcidchar",false));
        auto unicode=cmap(pdf,spaces+
            "4 beginbfchar <48> <0048> <20> <0020> <0020> <0041> <f08040> <4e00> endbfchar "
            "2 beginbfrange <8140> <8141> <0041> <fffffffe> <ffffffff> <4e00> endbfrange",true,"/Base-U");
        auto corrected=derived(pdf,unicode,"1 beginbfchar <0020> <4e2d> endbfchar",true,"/Mid-U");
        font.replaceKey("/ToUnicode",derived(pdf,corrected,
            "/Mid-U usecmap 1 beginbfchar <8141> <56fd> endbfchar",true));
    });
}

// A simple font embeds its own cmap. Keep original byte widths
// independent from the glyph selection and from the optional ToUnicode.
inline std::string simple_ttf(const std::string& content,bool grid,auto configure,bool form=false)
{
    const auto path=std::filesystem::path(__FILE__).parent_path().parent_path()/
                    "fixtures"/"fonts"/(grid?"QuantaGrid.ttf":"Roboto-Regular.ttf");
    std::ifstream file(path,std::ios::binary);
    std::string bytes{std::istreambuf_iterator<char>(file),{}};
    const auto base=native_form_fixture::simple(form?"/Tile Do":content,form?content:"",
        "/BBox [0 0 128 64] /Resources << >>");
    auto pdf=QPDF::create();
    pdf->processMemoryFile("simple TrueType",base.data(),base.size());
    auto page=pdf->getAllPages().front();
    page.replaceKey("/MediaBox",Obj::parse("[0 0 128 64]"));
    auto resources=page.getKey("/Resources");
    if(form)resources=resources.getKey("/XObject").getKey("/Tile").getDict().getKey("/Resources");
    auto font=pdf->makeIndirectObject(Obj::parse("<< /Type /Font /Subtype /TrueType "
        "/FirstChar 32 /LastChar 255 /Encoding /WinAnsiEncoding >>"));
    auto desc=pdf->makeIndirectObject(Obj::parse(grid?
        "<< /Type /FontDescriptor /FontName /QuantaGrid-Regular /Flags 32 /FontBBox [0 0 1000 1000] "
        "/ItalicAngle 0 /Ascent 1000 /Descent 0 /CapHeight 875 /StemV 90 >>":
        "<< /Type /FontDescriptor /FontName /Roboto-Regular /Flags 32 /FontBBox [-1509 -555 2352 2163] "
        "/ItalicAngle 0 /Ascent 928 /Descent -244 /CapHeight 711 /StemV 80 >>"));
    font.replaceKey("/BaseFont",desc.getKey("/FontName"));
    font.replaceKey("/FontDescriptor",desc);
    auto widths=Obj::newArray();
    for(int code=32;code<=255;++code) {
        int width=0;
        if(grid)width=code=='H'?750:code==32?250:code==160?500:0;
        else width=code=='H'?713:(code=='e'||code==233)?530:code=='l'?243:code=='o'?570:0;
        widths.appendItem(Obj::newInteger(width));
    }
    font.replaceKey("/Widths",widths);
    configure(*pdf,font,desc,bytes);
    auto program=pdf->newStream(bytes);
    program.getDict().replaceKey("/Length1",Obj::newInteger(static_cast<long long>(bytes.size())));
    desc.replaceKey("/FontFile2",program);
    auto fonts=Obj::newDictionary();
    fonts.replaceKey("/F",font);
    resources.replaceKey("/Font",fonts);
    return native_form_fixture::write(*pdf);
}

inline std::string grid_post()
{
    // v2 has arbitrary string indices. GID 3 names custom entry 259,
    // GID 4 uses the standard A name, and GID 5 competes with the cmap.
    std::string table(32u,'\0');
    table[1]=2;
    for(unsigned word:{7,0,260,3,259,36,258,261}) {
        table.push_back(char(word>>8u));
        table.push_back(char(word));
    }
    for(const std::string name:{"uni4E2D","gridMiddle","gridCountry","gridHook"}) {
        table.push_back(char(name.size()));
        table.append(name);
    }
    return table;
}

inline std::string named_grid(const std::string& changes,const std::string& post=grid_post(),
    bool unicode=true,bool form=false)
{
    return simple_ttf("BT /F 16 Tf 2 Tw <48a02048> Tj ET",true,
        [&](QPDF& pdf,Obj font,Obj,std::string& program) {
            program=native_pdf_font_program(program,{},post);
            font.replaceKey("/Encoding",Obj::parse(
                "<< /BaseEncoding /WinAnsiEncoding /Differences ["+changes+"] >>"));
            font.getKey("/Widths").setArrayItem(72-32,Obj::newInteger(1000));
            if(unicode)font.replaceKey("/ToUnicode",cmap(pdf,
                "1 begincodespacerange <00> <ff> endcodespacerange "
                "3 beginbfchar <48> <4e2d> <a0> <0048> <20> <0020> endbfchar",true));
        },form);
}
}
#endif

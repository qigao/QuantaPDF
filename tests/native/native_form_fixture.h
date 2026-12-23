#ifndef QUANTAPDF_NATIVE_FORM_FIXTURE_H
#define QUANTAPDF_NATIVE_FORM_FIXTURE_H
#include "native_graphics_state_fixture.h"

namespace native_form_fixture {
using Object=QPDFObjectHandle;

inline Object stream(QPDF& pdf,const std::string& bytes,const std::string& dict)
{
    auto result=pdf.newStream(bytes);
    auto entries=Object::parse(dict);
    for(const auto& key:entries.getKeys())result.getDict().replaceKey(key,entries.getKey(key));
    return result;
}

inline std::string write(QPDF& pdf)
{
    QPDFWriter writer(pdf);
    writer.setOutputMemory();
    writer.write();
    auto buffer=writer.getBufferSharedPointer();
    return {reinterpret_cast<const char*>(buffer->getBuffer()),buffer->getSize()};
}

inline std::string simple(const std::string& page_content,const std::string& form_content,
    const std::string& entries="/BBox [0 0 4 4]",unsigned depth=1u)
{
    auto pdf=QPDF::create();
    pdf->emptyPDF();
    auto root=pdf->getRoot().getKey("/Pages");
    auto page=pdf->makeIndirectObject(Object::parse("<< /Type /Page /MediaBox [0 0 12 8] >>"));
    page.replaceKey("/Parent",root);
    root.replaceKey("/Kids",Object::newArray({page}));
    root.replaceKey("/Count",Object::newInteger(1));
    page.replaceKey("/Contents",pdf->newStream(page_content));
    auto resources=Object::parse("<< /ExtGState << /Half << /ca .5 /CA .25 >> >> /XObject <<>> >>");
    auto objects=resources.getKey("/XObject");
    page.replaceKey("/Resources",resources);
    for(unsigned i=1u;i<depth;++i) {
        auto child=stream(*pdf,"/Tile Do","<< /Subtype /Form /BBox [0 0 8 8] /Resources << /XObject <<>> >> >>");
        objects.replaceKey("/Tile",child);
        objects=child.getDict().getKey("/Resources").getKey("/XObject");
    }
    objects.replaceKey("/Tile",stream(*pdf,form_content,"<< /Subtype /Form "+entries+" >>"));
    return write(*pdf);
}

inline std::string mixed(bool expanded)
{
    const auto bytes=native_graphics_fixture::create_alpha_group("","0 0 5 3 re f").bytes;
    auto pdf=QPDF::create();
    pdf->processMemoryFile("Form resources",bytes.data(),bytes.size());
    auto page=pdf->getAllPages().front();
    auto resources=page.getKey("/Resources");
    auto objects=resources.getKey("/XObject");
    auto image=stream(*pdf,std::string("\0\xff\xff",3u),
        "<< /Subtype /Image /Width 1 /Height 1 /BitsPerComponent 8 /ColorSpace /DeviceRGB >>");
    auto inner=stream(*pdf,"/Local cs 0 1 0 scn /Half gs 0 0 3 4 re f "
        "q 2 0 0 2 0 0 cm /Plain Do Q",
        "<< /Subtype /Form /BBox [0 0 2.5 3] /Matrix [1 0 0 1 2 0] >>");
    auto outer=stream(*pdf,"BT 0 1 Td <002d> Tj ET /Part Do "
        "1 0 0 0 k BT /F 2 Tf 3 1 Td <0001> Tj ET",
        "<< /Type /XObject /Subtype /Form /FormType 1 /BBox [0 0 4 4] /Matrix [1 0 0 1 1 0] >>");
    // The first show inherits the caller's selected font. The second
    // selects a different local /F whose CID 1 maps to the same H outline.
    auto local=Object::parse("<< /Font <<>> /XObject <<>> /ExtGState << /Half << /ca .25 >> >> "
        "/ColorSpace << /Local /DeviceRGB >> >>");
    auto font=resources.getKey("/Font").getKey("/F").shallowCopy();
    auto cid=font.getKey("/DescendantFonts").getArrayItem(0).shallowCopy();
    cid.replaceKey("/CIDToGIDMap",pdf->newStream(std::string("\0\0\0\x2d",4u)));
    cid.replaceKey("/W",Object::parse("[1 [713]]"));
    font.replaceKey("/DescendantFonts",Object::newArray({pdf->makeIndirectObject(cid)}));
    local.getKey("/Font").replaceKey("/F",pdf->makeIndirectObject(font));
    local.getKey("/XObject").replaceKey("/Part",inner);
    local.getKey("/XObject").replaceKey("/Plain",image);
    outer.getDict().replaceKey("/Resources",local);
    auto nested=local.shallowCopy();
    nested.replaceKey("/XObject",Object::newDictionary());
    nested.getKey("/XObject").replaceKey("/Plain",image);
    inner.getDict().replaceKey("/Resources",nested);
    objects.replaceKey("/Tile",outer);
    objects.replaceKey("/Cyan",image);
    resources.replaceKey("/ColorSpace",Object::parse("<< /Local /DeviceGray >>"));
    const std::string prefix="1 0 0 rg BT /F 4 Tf 0 1 Td <0051> Tj ET q /Alpha gs ";
    const std::string suffix=" Q /Half gs BT 6 1 Td <002d> Tj ET q 2 0 0 2 9 1 cm /Plain Do Q";
    const std::string direct="q 1 0 0 1 1 0 cm 0 0 4 4 re W n BT 0 1 Td <002d> Tj ET "
        "q 1 0 0 1 2 0 cm 0 0 2.5 3 re W n 0 1 0 rg /Quarter gs 0 0 3 4 re f "
        "q 2 0 0 2 0 0 cm /Cyan Do Q Q 0 1 1 rg BT /F 2 Tf 3 1 Td <002d> Tj ET Q";
    page.replaceKey("/Contents",pdf->newStream(prefix+(expanded?direct:"/Tile Do")+suffix));
    return write(*pdf);
}
}
#endif

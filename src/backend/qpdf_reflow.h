#ifndef QUANTAPDF_BACKEND_QPDF_REFLOW_H
#define QUANTAPDF_BACKEND_QPDF_REFLOW_H

#include <quantapdf/quantapdf.h>
#include <qpdf/QPDFObjectHandle.hh>
#include <span>
#include <string>
#include <vector>

class QPDF;
struct quantapdf_backend_paragraph;

struct quantapdf_reflow_content {
    QPDFObjectHandle font;
    std::string style;
    std::vector<std::string> shows;
};

quantapdf_status quantapdf_qpdf_layout_paragraph(
    QPDF& pdf, const quantapdf_backend_paragraph& paragraph,
    std::span<const quantapdf_pdf_text_frame> frames,
    quantapdf_reflow_content& content);

#endif

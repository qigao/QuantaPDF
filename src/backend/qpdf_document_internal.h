#ifndef QUANTAPDF_QPDF_DOCUMENT_INTERNAL_H
#define QUANTAPDF_QPDF_DOCUMENT_INTERNAL_H

/* Private structure-provider state. No renderer or public ABI types escape. */
#include "qpdf_document.h"
#include <qpdf/QPDF.hh>
#include <qpdf/QPDFExc.hh>
#include <memory>
#include <vector>

struct quantapdf_qpdf_document {
    std::shared_ptr<QPDF> pdf;
    unsigned char const *source_data;
    size_t source_size;
    char const *password;
};

struct quantapdf_qpdf_page_geometry {
    QPDFObjectHandle page;
    double media[4];
    double crop[4];
    double left, bottom, right, top;
    double user_unit, public_width, public_height;
    bool has_explicit_crop;
    int rotation;
};

quantapdf_status quantapdf_status_from_qpdf(QPDFExc const& error) noexcept;

quantapdf_status quantapdf_qpdf_write_memory(QPDF& pdf,
    unsigned char **data,size_t *size,int *test_fault=nullptr,const char *minimum_version=nullptr);

struct quantapdf_backend_content_request;
struct quantapdf_qpdf_edit;
quantapdf_status quantapdf_qpdf_borrow_edit(
    quantapdf_qpdf_edit *edit,QPDF **pdf) noexcept;
quantapdf_status quantapdf_qpdf_page_content(
    quantapdf_qpdf_edit& edit, QPDF& pdf, int page_index,
    const quantapdf_backend_content_request& request) noexcept;
struct quantapdf_qpdf_page_change {
    QPDFObjectHandle page,resources,contents;
};
void quantapdf_qpdf_publish_pages(quantapdf_qpdf_edit& edit,
    std::vector<quantapdf_qpdf_page_change>& pages);

QPDFObjectHandle quantapdf_qpdf_inherited_value(QPDFObjectHandle page,
    char const *key);
quantapdf_status quantapdf_qpdf_load_page_geometry(QPDF& pdf, int page_index,
    quantapdf_qpdf_page_geometry *out_geometry);
void quantapdf_qpdf_pdf_point_to_public(
    quantapdf_qpdf_page_geometry const& geometry, double raw_x, double raw_y,
    double *out_x, double *out_y);

#endif

#include "backend/qpdf_document.h"
#include "backend/document_backend.h"

#include <stdio.h>
#include <stdlib.h>

static void check_impl(int condition, const char *expression, int line)
{
    if (!condition) {
        fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, line, expression);
        exit(EXIT_FAILURE);
    }
}

#define CHECK(expression) check_impl((expression), #expression, __LINE__)

void quantapdf_test_backend_dispatch(void);

static unsigned char *read_fixture(const char *path, size_t *out_size)
{
    FILE *file;
    long length;
    unsigned char *data;

    *out_size = 0;
#if defined(_WIN32)
    if (fopen_s(&file, path, "rb") != 0)
        return NULL;
#else
    file = fopen(path, "rb");
    if (file == NULL)
        return NULL;
#endif
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    length = ftell(file);
    if (length <= 0) {
        fclose(file);
        return NULL;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }

    data = (unsigned char *)malloc((size_t)length);
    if (data == NULL) {
        fclose(file);
        return NULL;
    }
    if (fread(data, 1, (size_t)length, file) != (size_t)length) {
        free(data);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *out_size = (size_t)length;
    return data;
}

static void check_document(const unsigned char *data, size_t size,
                           int expected_pages, float side)
{
    const quantapdf_backend_ops *ops = quantapdf_builtin_backend_ops();
    void *document = NULL;
    void *page = NULL;
    int count = 0;
    quantapdf_rect bounds = {0};

    CHECK(ops->open_memory(data, size, NULL, &document) == QUANTAPDF_OK);
    CHECK(document != NULL);
    CHECK(ops->page_count(document, &count) == QUANTAPDF_OK);
    CHECK(count == expected_pages);
    CHECK(ops->load_page(document, 0, &page) == QUANTAPDF_OK);
    CHECK(page != NULL);
    CHECK(ops->page_bounds(page, &bounds) == QUANTAPDF_OK);
    CHECK(bounds.x0 == 0.0f && bounds.y0 == 0.0f);
    CHECK(bounds.x1 == side && bounds.y1 == side);
    ops->drop_page(page);
    ops->close(document);
}

static void check_blank_page(void)
{
    quantapdf_document *document = NULL;
    quantapdf_page *page = NULL;
    quantapdf_bitmap *bitmap = NULL;
    const unsigned char *data = NULL;
    int width, height, stride, components;
    size_t size;

    CHECK(quantapdf_open(ONE_PAGE_PDF, NULL, &document) == QUANTAPDF_OK);
    CHECK(quantapdf_load_page(document, 0, &page) == QUANTAPDF_OK);
    quantapdf_close(document);
    CHECK(quantapdf_render_page(page, &bitmap) == QUANTAPDF_OK);
    quantapdf_drop_page(page);
    CHECK(quantapdf_bitmap_dimensions(bitmap, &width, &height,
                                     &stride, &components) == QUANTAPDF_OK);
    CHECK(width == 72 && height == 72 && components == 3 && stride == 72 * 3);
    CHECK(quantapdf_bitmap_data(bitmap, &data, &size) == QUANTAPDF_OK);
    CHECK(size == (size_t)height * (size_t)stride);
    for (size_t i = 0; i < size; ++i)
        CHECK(data[i] == 255);
    quantapdf_drop_bitmap(bitmap);
}

int main(void)
{
    const quantapdf_backend_ops *ops = quantapdf_builtin_backend_ops();
    unsigned char *data;
    size_t size;
    int sentinel = 0;
    void *backend = &sentinel;
    quantapdf_qpdf_document *qpdf_document = NULL;
    int qpdf_page_count = 0;
    unsigned char *rewritten_data = NULL;
    size_t rewritten_size = 0;

    quantapdf_test_backend_dispatch();
    check_blank_page();
    data = read_fixture(ONE_PAGE_PDF, &size);
    CHECK(data != NULL);
    CHECK(ops->open_memory(NULL, size, NULL, &backend) == QUANTAPDF_ERROR_ARGUMENT);
    CHECK(backend == NULL);
    CHECK(ops->open_memory(data, size, NULL, NULL) == QUANTAPDF_ERROR_ARGUMENT);
    ops->close(NULL);
    for (int iteration = 0; iteration < 100; ++iteration)
        check_document(data, size, 1, 72.0f);

    CHECK(quantapdf_qpdf_open_memory(
        data, size, NULL, &qpdf_document) == QUANTAPDF_OK);
    CHECK(qpdf_document != NULL);
    CHECK(quantapdf_qpdf_page_count(
        qpdf_document, &qpdf_page_count) == QUANTAPDF_OK);
    CHECK(qpdf_page_count == 1);
    quantapdf_qpdf_close(qpdf_document);

    CHECK(quantapdf_qpdf_rewrite_memory(
        data, size, &rewritten_data, &rewritten_size) == QUANTAPDF_OK);
    CHECK(rewritten_data != NULL);
    CHECK(rewritten_size != 0);
    check_document(rewritten_data, rewritten_size, 1, 72.0f);
    free(rewritten_data);
    free(data);

    data = read_fixture(POSTER_BASIC_PDF, &size);
    CHECK(data != NULL);
    check_document(data, size, 3, 200.0f);
    free(data);
    fprintf(stderr, "[quantapdf.backend_foundation] complete\n");
    return EXIT_SUCCESS;
}

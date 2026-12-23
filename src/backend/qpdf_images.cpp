#include "render/ir_image_sampling.h"
#include "qpdf_document_internal.h"
#include "qpdf_device_color.h"
#include "qpdf_image_stream.h"
#include "snapshot/image_snapshot.h"

#include <qpdf/QPDFExc.hh>
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
using Obj = QPDFObjectHandle;
constexpr size_t max_content_bytes = 8u * 1024u * 1024u;
constexpr size_t max_pixel_bytes = 64u * 1024u * 1024u;
constexpr size_t max_occurrences = 4096u;
using failure = quantapdf::detail::image_stream_error;
using quantapdf::detail::device_space;
using quantapdf::detail::qpdf_read_image_colors;
using quantapdf::detail::qpdf_read_stream;
void require(bool ok, quantapdf_status status = QUANTAPDF_ERROR_FORMAT)
{
    if (!ok) throw failure{status};
}

struct budget {
    size_t content = 0, pixels = 0, work = 0;
    void step() { require(work++ < 1000000u, QUANTAPDF_ERROR_UNSUPPORTED); }
};
using matrix = std::array<double, 6>;
constexpr matrix identity = {1, 0, 0, 1, 0, 0};
matrix concat(matrix const& p, matrix const& c)
{
    matrix result = {p[0]*c[0]+p[2]*c[1], p[1]*c[0]+p[3]*c[1],
        p[0]*c[2]+p[2]*c[3], p[1]*c[2]+p[3]*c[3],
        p[0]*c[4]+p[2]*c[5]+p[4], p[1]*c[4]+p[3]*c[5]+p[5]};
    for (double value : result) require(std::isfinite(value));
    return result;
}
double number(Obj value)
{
    require(value.isNumber());
    double result = value.getNumericValue();
    require(std::isfinite(result));
    return result;
}
matrix read_matrix(Obj value)
{
    if (value.isNull()) return identity;
    require(value.isArray() && value.getArrayNItems() == 6);
    matrix result;
    for (int i = 0; i < 6; ++i) result[static_cast<size_t>(i)] = number(value.getArrayItem(i));
    return result;
}

struct image_graphics {
    matrix ctm = identity;
    quantapdf::detail::device_color fill;
    double opacity = 1.0;
    bool external_mask = false, transfer = false;

    void check_default_space(Obj resources)
    {
        const auto spaces = resources.getKeyIfDict("/ColorSpace");
        if ((fill.space == device_space::gray && !spaces.getKeyIfDict("/DefaultGray").isNull()) ||
            (fill.space == device_space::rgb && !spaces.getKeyIfDict("/DefaultRGB").isNull()))
            fill = {device_space::unknown, {}};
    }
};

struct image_value {
    quantapdf_image_occurrence_internal info = {};
    std::vector<unsigned char> pixels;
};

image_value finish_image(image_value result, budget& limits, uint32_t width, uint32_t height,
                         unsigned components, unsigned bits, bool has_alpha)
{
    const unsigned channels = has_alpha ? 4u : 3u;
    if (!has_alpha) {
        const size_t count = size_t(width) * height;
        for (size_t i = 0; i < count; ++i)
            for (size_t c = 0; c < 3; ++c) result.pixels[i*3u+c] = result.pixels[i*4u+c];
        result.pixels.resize(count*3u);
    }
    require(width <= static_cast<size_t>(INT_MAX)/channels, QUANTAPDF_ERROR_UNSUPPORTED);
    limits.pixels += result.pixels.size();
    result.info.pixel_width = static_cast<int>(width);
    result.info.pixel_height = static_cast<int>(height);
    result.info.pixel_stride = static_cast<int>(width * channels);
    result.info.pixel_components = static_cast<int>(channels);
    result.info.components = static_cast<int>(components);
    result.info.bits_per_component = static_cast<int>(bits);
    result.info.has_alpha = has_alpha ? 1 : 0;
    result.info.pixel_size = result.pixels.size();
    return result;
}

image_value decode_stencil(Obj image, budget& limits, size_t pixel_limit, const image_graphics& graphics)
{
    require(graphics.fill.space != device_space::unknown, QUANTAPDF_ERROR_UNSUPPORTED);
    const auto plane = quantapdf::detail::qpdf_read_stencil(image, pixel_limit, 0u);
    // Match the renderer's constant RGB texel, then apply occurrence opacity.
    std::array<unsigned char, 4> ink{};
    for (size_t c = 0; c < 3; ++c) {
        const auto channel = static_cast<unsigned char>(graphics.fill.rgb[c] * 255.0 + 0.5);
        ink[c] = static_cast<unsigned char>(channel * graphics.opacity + 0.5);
    }
    ink[3] = static_cast<unsigned char>(255.0 * graphics.opacity + 0.5);
    image_value result;
    result.pixels.resize(plane.bytes.size() * 4u);
    bool has_alpha = ink[3] != 255u;
    for (size_t i = 0; i < plane.bytes.size(); ++i) {
        if (plane.bytes[i]) std::copy(ink.begin(), ink.end(), result.pixels.data() + 4u*i);
        else has_alpha = true;
    }
    return finish_image(std::move(result), limits, plane.width, plane.height, 1u, 1u, has_alpha);
}

image_value decode_image(Obj image, Obj resources, budget& limits, const image_graphics& graphics)
{
    const size_t pixel_limit = (max_pixel_bytes - limits.pixels) / 4u;
    Obj dict = image.getDict();
    Obj stencil = dict.getKey("/ImageMask");
    require(stencil.isNull() || stencil.isBool());
    if (stencil.isBool() && stencil.getBoolValue()) return decode_stencil(image, limits, pixel_limit, graphics);
    const double opacity = graphics.opacity;
    auto colors = qpdf_read_image_colors(image, resources, pixel_limit, true);
    const auto& source = colors.samples;
    const size_t count = static_cast<size_t>(source.width) * source.height;
    Obj soft = dict.getKey("/SMask"), mask = dict.getKey("/Mask");
    const bool soft_mask = !soft.isNull() && !soft.isNameAndEquals("/None");
    const size_t mask_limit = pixel_limit - count;
    const size_t color_bytes = source.bytes.size() + colors.palette.size();
    quantapdf::detail::image_alpha_plane alpha;
    std::optional<std::array<double, 4u>> matte;
    std::vector<unsigned> color_key;
    if (soft_mask) {
        auto decoded = quantapdf::detail::qpdf_read_soft_mask(soft, colors, mask_limit);
        alpha = std::move(decoded.alpha);
        matte = decoded.matte;
    } else if (mask.isStream()) {
        alpha = quantapdf::detail::qpdf_read_stencil(mask, mask_limit, color_bytes);
    } else {
        color_key = quantapdf::detail::qpdf_read_color_key(mask, source);
    }
    if (!matte) colors.convert_cmyk_palette();
    image_value result;
    result.pixels.resize(count * 4u);
    bool has_alpha = false;
    for (size_t y = 0; y < source.height; ++y) {
        for (size_t x = 0; x < source.width; ++x) {
            double a = 1.0;
            if (alpha.width != 0u) {
                const auto sample = qp_sample_image_mask(alpha.bytes.data(),
                    alpha.width, alpha.height, alpha.interpolate, alpha.bits,
                    (double(x) + 0.5) / source.width, (double(y) + 0.5) / source.height);
                if (alpha.bits == 1u)
                    a = ((sample.sum + sample.weight / 2u) / sample.weight) / 255.0;
                else
                    a = static_cast<double>(sample.sum) / (sample.maximum * sample.weight);
            }
            if (!color_key.empty() && quantapdf::detail::image_sample_is_masked(source, color_key, x, y))
                a = 0.0;
            const unsigned final_alpha = static_cast<unsigned>(a * opacity * 255.0 + 0.5);
            has_alpha = has_alpha || final_alpha != 255u;
            const size_t offset = (y * source.width + x)*4u;
            if (matte) {
                const auto rgb = quantapdf::detail::image_unblend_matte(colors, *matte, x, y, a);
                for (unsigned c = 0; c < 3; ++c)
                    result.pixels[offset+c] = static_cast<unsigned char>(rgb[c] * a * opacity * 255.0 + 0.5);
            } else {
                const auto rgb = colors.rgb(x, y);
                for (unsigned c = 0; c < 3; ++c)
                    result.pixels[offset+c] = static_cast<unsigned char>(rgb[c] * a * opacity + 0.5);
            }
            result.pixels[offset+3u] = static_cast<unsigned char>(final_alpha);
        }
    }
    return finish_image(std::move(result), limits, source.width, source.height,
        colors.indexed() ? 3u : source.channels, source.bits, has_alpha);
}

struct projection {
    QPDF parser;
    Obj page_resources;
    quantapdf_qpdf_page_geometry geometry;
    budget limits;
    std::set<QPDFObjGen> active_forms;
    std::vector<image_value> images;
    projection(quantapdf_qpdf_page_geometry const& value, Obj resources) :
        page_resources(resources), geometry(value)
    { parser.emptyPDF(); parser.setSuppressWarnings(true); }
    void content(Obj streams, Obj resources, image_graphics const& initial, size_t depth);
    void draw(Obj object, Obj resources, image_graphics const& graphics, size_t depth)
    {
        limits.step();
        require(object.isStream());
        Obj dict = object.getDict(), type = dict.getKey("/Subtype");
        require(type.isName());
        if (type.getName() == "/Form") {
            require(depth < 32u, QUANTAPDF_ERROR_UNSUPPORTED);
            require(active_forms.insert(object.getObjGen()).second);
            Obj own = dict.getKey("/Resources");
            require(own.isNull() || own.isDictionary());
            auto child = graphics;
            child.ctm = concat(graphics.ctm, read_matrix(dict.getKey("/Matrix")));
            content(object, own.isNull() ? page_resources : own, child, depth+1u);
            active_forms.erase(object.getObjGen());
            return;
        }
        require(type.getName() == "/Image", QUANTAPDF_ERROR_UNSUPPORTED);
        require(!graphics.external_mask && !graphics.transfer, QUANTAPDF_ERROR_UNSUPPORTED);
        require(images.size() < max_occurrences, QUANTAPDF_ERROR_UNSUPPORTED);
        auto image = decode_image(object, resources, limits, graphics);
        auto const& ctm = graphics.ctm;
        auto point = [&](double x, double y) {
            double px = 0, py = 0;
            quantapdf_qpdf_pdf_point_to_public(geometry,
                ctm[0]*x+ctm[2]*y+ctm[4], ctm[1]*x+ctm[3]*y+ctm[5], &px, &py);
            quantapdf_point result = {px,py};
            require(std::isfinite(result.x) && std::isfinite(result.y));
            return result;
        };
        image.info.quad = {point(0,1), point(1,1), point(0,0), point(1,0)};
        images.push_back(std::move(image));
    }
};

/* This observer interprets placement/resources, stencil color and nonstroking opacity.
 * Other paint/text/Clip operators do not change image occurrence quads.
 * Inline images and Do share the same placement and pixel budgets.
 * Unknown operators fail the whole inventory. */
class content_reader final : public Obj::ParserCallbacks {
public:
    content_reader(projection& owner, Obj resources, image_graphics const& initial, size_t depth) :
        owner(owner), resources(resources), graphics(initial), depth(depth)
    {
        if (depth == 0u) graphics.check_default_space(resources);
    }
    void handleObject(Obj object) override
    {
        owner.limits.step();
        if (inline_image) {
            if (inline_image->consume(object)) {
                QPDF scratch;
                owner.draw(inline_image->stream(scratch, resources), resources, graphics, depth);
                inline_image.reset();
            }
            return;
        }
        require(!object.isInlineImage());
        if (!object.isOperator()) {
            require(args.size() < 64u, QUANTAPDF_ERROR_UNSUPPORTED);
            args.push_back(object); return;
        }
        std::string op = object.getOperatorValue();
        require(op != "ID" && op != "EI");
        if (op == "BI") {
            require(args.empty() && !in_text);
            inline_image.emplace();
        } else if (op == "q") {
            require(args.empty()); require(stack.size() < 128u, QUANTAPDF_ERROR_UNSUPPORTED);
            stack.push_back(graphics);
        } else if (op == "Q") {
            require(args.empty() && !stack.empty()); graphics = stack.back(); stack.pop_back();
        } else if (op == "cm") {
            require(args.size() == 6u); matrix change;
            for (size_t i = 0; i < 6; ++i) change[i] = number(args[i]);
            graphics.ctm = concat(graphics.ctm, change);
        } else if (quantapdf::detail::fill_color_operator(op)) {
            const auto status = quantapdf::detail::observe_fill(graphics.fill, resources, op, args);
            // Ordinary image samples never depend on the current paint color.
            if (status == QUANTAPDF_ERROR_UNSUPPORTED) graphics.fill = {device_space::unknown, {}};
            else {
                require(status == QUANTAPDF_OK, status);
                graphics.check_default_space(resources);
            }
        } else if (op == "Do") {
            require(args.size() == 1u && args[0].isName());
            require(resources.isDictionary());
            Obj objects = resources.getKey("/XObject");
            require(objects.isDictionary());
            owner.draw(objects.getKey(args[0].getName()), resources, graphics, depth);
        } else if (op == "gs") {
            require(args.size() == 1u && args[0].isName() && resources.isDictionary());
            Obj states = resources.getKey("/ExtGState"); require(states.isDictionary());
            Obj state = states.getKey(args[0].getName()); require(state.isDictionary());
            Obj alpha = state.getKey("/ca");
            if (!alpha.isNull()) graphics.opacity = std::clamp(number(alpha),0.0,1.0);
            Obj mask = state.getKey("/SMask");
            if (!mask.isNull()) graphics.external_mask = !(mask.isName() && mask.getName() == "/None");
            Obj transfer = state.getKey("/TR2");
            if (transfer.isNull()) transfer = state.getKey("/TR");
            if (!transfer.isNull()) graphics.transfer = !(transfer.isName() &&
                (transfer.getName() == "/Identity" || transfer.getName() == "/Default"));
        } else {
            struct grammar { char const *name; size_t count; };
            static const grammar ignored[] = {
                {"w",1},{"J",1},{"j",1},{"M",1},{"d",2},{"ri",1},{"i",1},
                {"m",2},{"l",2},{"c",6},{"v",4},{"y",4},{"h",0},{"re",4},
                {"S",0},{"s",0},{"f",0},{"F",0},{"f*",0},{"B",0},{"B*",0},
                {"b",0},{"b*",0},{"n",0},{"W",0},{"W*",0},{"BT",0},{"ET",0},
                {"Tc",1},{"Tw",1},{"Tz",1},{"TL",1},{"Tf",2},{"Tr",1},{"Ts",1},
                {"Td",2},{"TD",2},{"Tm",6},{"T*",0},{"Tj",1},{"TJ",1},{"'",1},{"\"",3},
                {"d0",2},{"d1",6},{"CS",1},{"G",1},{"RG",3},
                {"K",4},{"sh",1},{"MP",1},{"DP",2},{"BMC",1},{"BDC",2},
                {"EMC",0},{"BX",0},{"EX",0}};
            bool found = false;
            for (auto const& spec : ignored)
                if (op == spec.name) { require(args.size() == spec.count); found = true; break; }
            if (op == "SC" || op == "SCN") {
                require(!args.empty() && args.size() <= 32u); found = true;
            }
            require(found, QUANTAPDF_ERROR_UNSUPPORTED);
            if (op == "BT") in_text = true;
            if (op == "ET") in_text = false;
        }
        args.clear();
    }
    void handleEOF() override { require(!inline_image && args.empty() && stack.empty()); }
private:
    std::optional<quantapdf::detail::inline_image_reader> inline_image;
    bool in_text = false;
    projection& owner;
    Obj resources;
    image_graphics graphics;
    size_t depth;
    std::vector<image_graphics> stack;
    std::vector<Obj> args;
};

void projection::content(Obj streams, Obj resources, image_graphics const& initial, size_t depth)
{
    std::vector<unsigned char> bytes;
    auto append = [&](Obj stream) {
        limits.step();
        require(limits.content < max_content_bytes, QUANTAPDF_ERROR_UNSUPPORTED);
        auto part = qpdf_read_stream(stream, max_content_bytes - limits.content - 1u, qpdf_dl_specialized);
        limits.content += part.size()+1u;
        bytes.insert(bytes.end(), part.begin(), part.end()); bytes.push_back('\n');
    };
    if (streams.isArray()) {
        require(streams.getArrayNItems() <= 1024, QUANTAPDF_ERROR_UNSUPPORTED);
        for (int i = 0; i < streams.getArrayNItems(); ++i) append(streams.getArrayItem(i));
    } else if (!streams.isNull()) append(streams);
    Obj decoded = parser.newStream(std::string(bytes.begin(), bytes.end()));
    content_reader reader(*this, resources, initial, depth);
    decoded.parseAsContents(&reader);
    require(!parser.anyWarnings());
}

void dispose(quantapdf_image_page *snapshot)
{
    if (snapshot == nullptr) return;
    for (size_t i = 0; i < snapshot->count; ++i) std::free(snapshot->items[i].pixels);
    std::free(snapshot->items); std::free(snapshot);
}
}

extern "C" quantapdf_status quantapdf_qpdf_extract_images(
    quantapdf_qpdf_document *document, int page_index, quantapdf_image_page **out_images)
{
    if (out_images == nullptr) return QUANTAPDF_ERROR_ARGUMENT;
    *out_images = nullptr;
    if (document == nullptr || page_index < 0) return QUANTAPDF_ERROR_ARGUMENT;
    try {
        quantapdf_qpdf_page_geometry geometry = {};
        auto status = quantapdf_qpdf_load_page_geometry(*document->pdf, page_index, &geometry);
        if (status != QUANTAPDF_OK) return status;
        Obj resources = quantapdf_qpdf_inherited_value(geometry.page, "/Resources");
        require(resources.isNull() || resources.isDictionary());
        projection project(geometry, resources);
        project.content(geometry.page.getKey("/Contents"), resources, image_graphics{}, 0u);
        std::unique_ptr<quantapdf_image_page, decltype(&dispose)> result(
            static_cast<quantapdf_image_page *>(std::calloc(1u, sizeof(quantapdf_image_page))), dispose);
        require(result != nullptr, QUANTAPDF_ERROR_NOMEM);
        if (!project.images.empty()) {
            result->items = static_cast<quantapdf_image_occurrence_internal *>(
                std::calloc(project.images.size(), sizeof(*result->items)));
            require(result->items != nullptr, QUANTAPDF_ERROR_NOMEM);
        }
        result->count = project.images.size();
        for (size_t i = 0; i < project.images.size(); ++i) {
            auto const& source = project.images[i];
            auto& target = result->items[i]; target = source.info;
            target.pixels = static_cast<unsigned char *>(std::malloc(source.pixels.size()));
            require(target.pixels != nullptr, QUANTAPDF_ERROR_NOMEM);
            std::memcpy(target.pixels, source.pixels.data(), source.pixels.size());
        }
        *out_images = result.release(); return QUANTAPDF_OK;
    } catch (failure const& error) { return error.status; }
      catch (std::bad_alloc const&) { return QUANTAPDF_ERROR_NOMEM; }
      catch (std::length_error const&) { return QUANTAPDF_ERROR_UNSUPPORTED; }
      catch (QPDFExc const&) { return QUANTAPDF_ERROR_FORMAT; }
      catch (std::runtime_error const&) { return QUANTAPDF_ERROR_FORMAT; }
      catch (...) { return QUANTAPDF_ERROR_BACKEND; }
}

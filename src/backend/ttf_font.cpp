#include "ttf_font.h"
#include "glyph_names.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <cmath>
#include <cstring>
#include <limits>
#include <new>

namespace quantapdf::detail {
namespace {

uint16_t be16(unsigned char const* p)
{
    return static_cast<uint16_t>(
        (static_cast<uint16_t>(p[0]) << 8u) |
        static_cast<uint16_t>(p[1]));
}

int16_t bes16(unsigned char const* p)
{
    return static_cast<int16_t>(be16(p));
}

uint32_t be32(unsigned char const* p)
{
    return (static_cast<uint32_t>(p[0]) << 24u) |
        (static_cast<uint32_t>(p[1]) << 16u) |
        (static_cast<uint32_t>(p[2]) << 8u) |
        static_cast<uint32_t>(p[3]);
}

int32_t bes32(unsigned char const* p)
{
    return static_cast<int32_t>(be32(p));
}

struct table_view {
    size_t offset = 0u;
    size_t size = 0u;
    bool found = false;
};

bool find_table(
    unsigned char const* data,
    size_t size,
    char const tag[4],
    table_view* out)
{
    if (data == nullptr || out == nullptr || size < 12u)
        return false;
    uint16_t const count = be16(data + 4u);
    if (count > (size - 12u) / 16u)
        return false;
    for (uint16_t i = 0u; i < count; ++i) {
        size_t const at = 12u + static_cast<size_t>(i) * 16u;
        auto const* entry = data + at;
        if (std::memcmp(entry, tag, 4u) != 0)
            continue;
        size_t const offset = be32(entry + 8u);
        size_t const length = be32(entry + 12u);
        if (offset > size || length > size - offset)
            return false;
        out->offset = offset;
        out->size = length;
        out->found = true;
        return true;
    }
    return true;
}

bool select_cmap(
    unsigned char const* data,
    table_view cmap,
    ttf_mapping mapping,
    size_t* out_offset,
    size_t* out_size,
    uint16_t* out_format)
{
    if (!cmap.found || cmap.size < 4u)
        return false;
    auto const* table = data + cmap.offset;
    uint16_t const count = be16(table + 2u);
    if (count > (cmap.size - 4u) / 8u)
        return false;

    int best_priority = -1;
    size_t best_offset = 0u;
    size_t best_size = 0u;
    uint16_t best_format = 0u;
    for (uint16_t i = 0u; i < count; ++i) {
        size_t const rec_at = 4u + static_cast<size_t>(i) * 8u;
        auto const* rec = table + rec_at;
        uint16_t const platform = be16(rec);
        uint16_t const encoding = be16(rec + 2u);
        // PDF 32000-1 §9.6.6.4 specifies (3,1) for this WinAnsi path.
        if (mapping == ttf_mapping::pdf_winansi &&
            (platform != 3u || encoding != 1u))
            continue;
        size_t const relative = be32(rec + 4u);
        if (relative > cmap.size || cmap.size - relative < 4u)
            continue;
        auto const* sub = table + relative;
        uint16_t const format = be16(sub);
        size_t length = 0u;
        if (format == 4u) {
            length = be16(sub + 2u);
            if (length < 16u)
                continue;
        } else if (format == 12u) {
            if (cmap.size - relative < 16u)
                continue;
            length = be32(sub + 4u);
            if (length < 16u)
                continue;
        } else {
            continue;
        }
        if (length > cmap.size - relative)
            continue;

        int priority = -1;
        if (format == 12u && platform == 3u && encoding == 10u)
            priority = 50;
        else if (format == 12u && platform == 0u)
            priority = 40;
        else if (format == 4u && platform == 3u && encoding == 1u)
            priority = 30;
        else if (format == 4u && platform == 0u)
            priority = 20;
        if (priority <= best_priority)
            continue;
        best_priority = priority;
        best_offset = cmap.offset + relative;
        best_size = length;
        best_format = format;
    }
    if (best_priority < 0)
        return false;
    *out_offset = best_offset;
    *out_size = best_size;
    *out_format = best_format;
    return true;
}

std::string extract_postscript_name(
    unsigned char const* data,
    table_view name)
{
    if (!name.found || name.size < 6u)
        return "QuantaPDFFont";
    auto const* table = data + name.offset;
    uint16_t const count = be16(table + 2u);
    uint16_t const string_offset = be16(table + 4u);
    if (count > (name.size - 6u) / 12u || string_offset > name.size)
        return "QuantaPDFFont";

    std::string fallback;
    for (uint16_t i = 0u; i < count; ++i) {
        auto const* rec = table + 6u + static_cast<size_t>(i) * 12u;
        uint16_t const platform = be16(rec);
        uint16_t const name_id = be16(rec + 6u);
        size_t const length = be16(rec + 8u);
        size_t const offset = be16(rec + 10u);
        if (name_id != 6u || offset > name.size - string_offset ||
            length > name.size - string_offset - offset)
            continue;
        auto const* source = table + string_offset + offset;
        std::string candidate;
        if (platform == 0u || platform == 3u) {
            for (size_t j = 0u; j + 1u < length; j += 2u) {
                uint16_t const cp = be16(source + j);
                if (cp >= 33u && cp <= 126u && cp != '#' &&
                    cp != '%' && cp != '(' && cp != ')' &&
                    cp != '/' && cp != '<' && cp != '>' &&
                    cp != '[' && cp != ']' && cp != '{' &&
                    cp != '}')
                    candidate.push_back(static_cast<char>(cp));
                else if (cp == ' ')
                    candidate.push_back('-');
            }
        } else if (platform == 1u) {
            for (size_t j = 0u; j < length; ++j) {
                unsigned char const ch = source[j];
                if (ch >= 33u && ch <= 126u && ch != '#' &&
                    ch != '%' && ch != '(' && ch != ')' &&
                    ch != '/' && ch != '<' && ch != '>' &&
                    ch != '[' && ch != ']' && ch != '{' &&
                    ch != '}')
                    candidate.push_back(static_cast<char>(ch));
                else if (ch == ' ')
                    candidate.push_back('-');
            }
        }
        if (!candidate.empty())
            return candidate;
        if (fallback.empty())
            fallback = candidate;
    }
    return fallback.empty() ? "QuantaPDFFont" : fallback;
}

// The four parallel arrays borrow one bounded format 4 subtable.
struct format4_view {
    unsigned char const* data;
    size_t size;
    size_t count = 0u;

    format4_view(unsigned char const* sub, size_t length): data(sub), size(length)
    {
        if (size < 16u) return;
        auto const twice = be16(data + 6u);
        if (twice % 2u == 0u && twice <= (size - 16u) / 4u)
            count = twice / 2u;
    }
    uint16_t end(size_t i) const { return be16(data + 14u + 2u*i); }
    uint16_t start(size_t i) const { return be16(data + 16u + 2u*(count+i)); }
    size_t range_position(size_t i) const { return 16u + 2u*(3u*count+i); }
    bool valid_range(size_t i) const
    {
        size_t const pos = range_position(i);
        auto const range = be16(data + pos);
        if (!range) return true;
        return range % 2u == 0u && pos + range >= 16u + 8u*count &&
               pos + range + 2u*(end(i)-start(i)+1u) <= size;
    }
    // Ordered disjoint segments bound validation to one BMP pass, or
    // 256 entries for a symbol font. A bad reference is never a cmap miss.
    quantapdf_status validate(uint16_t glyph_count, uint16_t* symbol_prefix) const
    {
        if (!count || start(count-1u) != 0xffffu || end(count-1u) != 0xffffu ||
            !valid_range(count-1u)) return QUANTAPDF_ERROR_FORMAT;
        if (symbol_prefix) *symbol_prefix = start(0u) & 0xff00u;
        for (size_t i=0u; i+1u<count; ++i) {
            auto const first=start(i), last=end(i);
            if (last < first || last == 0xffffu || (i && first <= end(i-1u)) || !valid_range(i))
                return QUANTAPDF_ERROR_FORMAT;
            if (symbol_prefix && (first < *symbol_prefix || last >= *symbol_prefix + 256u))
                return QUANTAPDF_ERROR_UNSUPPORTED;
            for (unsigned code=first; code<=last; ++code)
                if (glyph(i,code) >= glyph_count) return QUANTAPDF_ERROR_FORMAT;
        }
        return QUANTAPDF_OK;
    }
    uint16_t glyph(size_t i, uint32_t code) const
    {
        auto const delta = be16(data + 16u + 2u*(2u*count+i));
        size_t const pos = range_position(i);
        auto const range = be16(data + pos);
        if (range == 0u) return static_cast<uint16_t>(code + delta);
        size_t const at = pos + range + 2u*(code - start(i));
        if (at + 2u > size) return 0u;
        auto const id = be16(data + at);
        return id == 0u ? 0u : static_cast<uint16_t>(id + delta);
    }
};

uint16_t glyph_format4(unsigned char const* sub, size_t size, uint32_t codepoint)
{
    format4_view const view(sub, size);
    for (size_t i = 0u; i < view.count; ++i) {
        if (codepoint <= view.end(i))
            return codepoint < view.start(i) ? 0u : view.glyph(i, codepoint);
    }
    return 0u;
}

// PDF 32000-1 §9.6.6.4 selects (3,0) by presence. Only its absence
// permits (1,0). A damaged preferred subtable must fail the whole read.
quantapdf_status select_symbol_cmap(ttf_font_face& face, table_view cmap)
{
    auto const* table = face.data + cmap.offset;
    if (cmap.size < 4u || be16(table) != 0u) return QUANTAPDF_ERROR_FORMAT;
    size_t const count = be16(table + 2u);
    if (count > (cmap.size - 4u) / 8u) return QUANTAPDF_ERROR_FORMAT;
    unsigned char const *windows = nullptr, *mac = nullptr;
    for (size_t i = 0u; i < count; ++i) {
        auto const* rec = table + 4u + 8u*i;
        auto const platform = be16(rec);
        if ((platform != 3u && platform != 1u) || be16(rec + 2u) != 0u) continue;
        auto& slot = platform == 3u ? windows : mac;
        if (slot) return QUANTAPDF_ERROR_FORMAT;
        slot = rec;
    }
    if (!windows && !mac) return QUANTAPDF_ERROR_UNSUPPORTED;
    size_t const at = be32((windows ? windows : mac) + 4u);
    if (at < 4u + 8u*count || at > cmap.size - 4u) return QUANTAPDF_ERROR_FORMAT;
    auto const* sub = table + at;
    auto const format = be16(sub);
    if (format != 0u && format != 4u && format != 6u) return QUANTAPDF_ERROR_UNSUPPORTED;
    size_t const length = be16(sub + 2u);
    if (length > cmap.size - at) return QUANTAPDF_ERROR_FORMAT;

    // One high byte applies to the entire font. Non-overlapping ranges
    // therefore bound validation to 256 glyph IDs, even with many segments.
    uint16_t prefix = 0u;
    if (format == 0u) {
        if (length != 262u) return QUANTAPDF_ERROR_FORMAT;
        for (size_t i = 0u; i < 256u; ++i)
            if (sub[6u + i] >= face.num_glyphs) return QUANTAPDF_ERROR_FORMAT;
    } else if (format == 6u) {
        if (length < 10u) return QUANTAPDF_ERROR_FORMAT;
        unsigned const first = be16(sub + 6u), entries = be16(sub + 8u);
        if (!entries || length != 10u + 2u*entries || first + entries > 65536u)
            return QUANTAPDF_ERROR_FORMAT;
        prefix = first & 0xff00u;
        if (first + entries > prefix + 256u) return QUANTAPDF_ERROR_UNSUPPORTED;
        for (size_t i = 0u; i < entries; ++i)
            if (be16(sub + 10u + 2u*i) >= face.num_glyphs) return QUANTAPDF_ERROR_FORMAT;
    } else {
        const auto status = format4_view(sub, length).validate(face.num_glyphs, &prefix);
        if (status != QUANTAPDF_OK) return status;
    }
    if (prefix && (!windows || (prefix != 0xf000u && prefix != 0xf100u && prefix != 0xf200u)))
        return QUANTAPDF_ERROR_UNSUPPORTED;
    face.cmap_format = format;
    face.cmap_offset = cmap.offset + at;
    face.cmap_size = length;
    face.symbol_prefix = prefix;
    return QUANTAPDF_OK;
}

uint16_t glyph_format12(
    unsigned char const* sub,
    size_t size,
    uint32_t codepoint)
{
    if (size < 16u)
        return 0u;
    uint32_t const groups = be32(sub + 12u);
    if (groups > (size - 16u) / 12u)
        return 0u;
    size_t low = 0u;
    size_t high = groups;
    while (low < high) {
        size_t const mid = low + (high - low) / 2u;
        auto const* group = sub + 16u + mid * 12u;
        uint32_t const first = be32(group);
        uint32_t const last = be32(group + 4u);
        if (codepoint < first) {
            high = mid;
        } else if (codepoint > last) {
            low = mid + 1u;
        } else {
            uint64_t const glyph =
                static_cast<uint64_t>(be32(group + 8u)) +
                static_cast<uint64_t>(codepoint - first);
            return glyph <= 0xffffu
                ? static_cast<uint16_t>(glyph)
                : 0u;
        }
    }
    return 0u;
}


void put16(std::vector<unsigned char>& bytes, size_t at, uint16_t value)
{
    bytes[at] = static_cast<unsigned char>(value >> 8u);
    bytes[at + 1u] = static_cast<unsigned char>(value & 0xffu);
}

void put32(std::vector<unsigned char>& bytes, size_t at, uint32_t value)
{
    bytes[at] = static_cast<unsigned char>(value >> 24u);
    bytes[at + 1u] = static_cast<unsigned char>((value >> 16u) & 0xffu);
    bytes[at + 2u] = static_cast<unsigned char>((value >> 8u) & 0xffu);
    bytes[at + 3u] = static_cast<unsigned char>(value & 0xffu);
}

void append16(std::vector<unsigned char>& bytes, uint16_t value)
{
    bytes.push_back(static_cast<unsigned char>(value >> 8u));
    bytes.push_back(static_cast<unsigned char>(value & 0xffu));
}

void append32(std::vector<unsigned char>& bytes, uint32_t value)
{
    bytes.push_back(static_cast<unsigned char>(value >> 24u));
    bytes.push_back(static_cast<unsigned char>((value >> 16u) & 0xffu));
    bytes.push_back(static_cast<unsigned char>((value >> 8u) & 0xffu));
    bytes.push_back(static_cast<unsigned char>(value & 0xffu));
}

void pad4(std::vector<unsigned char>& bytes)
{
    while ((bytes.size() & 3u) != 0u)
        bytes.push_back(0u);
}

uint32_t checksum_bytes(std::vector<unsigned char> const& bytes)
{
    uint32_t sum = 0u;
    for (size_t at = 0u; at < bytes.size(); at += 4u) {
        uint32_t word = 0u;
        for (size_t j = 0u; j < 4u; ++j) {
            word <<= 8u;
            if (at + j < bytes.size())
                word |= bytes[at + j];
        }
        sum += word;
    }
    return sum;
}

bool read_table_directory(
    unsigned char const* data,
    size_t size,
    std::map<std::string, table_view>* out)
{
    if (data == nullptr || out == nullptr || size < 12u)
        return false;
    out->clear();
    uint16_t const count = be16(data + 4u);
    if (count == 0u || count > (size - 12u) / 16u)
        return false;
    for (uint16_t i = 0u; i < count; ++i) {
        size_t const at = 12u + static_cast<size_t>(i) * 16u;
        std::string tag(
            reinterpret_cast<char const*>(data + at), 4u);
        size_t const offset = be32(data + at + 8u);
        size_t const length = be32(data + at + 12u);
        if (offset > size || length > size - offset ||
            out->find(tag) != out->end())
            return false;
        (*out)[tag] = {offset, length, true};
    }
    return true;
}

bool validate_glyph_index(
    int16_t format, size_t count,
    std::span<const unsigned char> loca, std::span<const unsigned char> glyf,
    ttf_glyph_index* out)
{
    if (format != 0 && format != 1)
        return false;
    ttf_glyph_index const index{loca.data(),glyf.data(),format == 0 ? 2u : 4u};
    if (loca.size() < count * index.stride)
        return false;
    // Validate the entire table, including unused glyphs and the sentinel.
    uint32_t previous = 0u;
    for (size_t i = 0u; i < count; ++i) {
        uint32_t const offset = index.offset(i);
        if (offset < previous || offset > glyf.size())
            return false;
        previous = offset;
    }
    *out = index;
    return true;
}

bool read_glyph_index(
    ttf_font_face const& face,
    std::map<std::string, table_view> const& tables,
    ttf_glyph_index* out)
{
    auto const head = tables.find("head");
    auto const loca = tables.find("loca");
    auto const glyf = tables.find("glyf");
    if (head == tables.end() || loca == tables.end() ||
        glyf == tables.end() || head->second.size < 54u)
        return false;
    return validate_glyph_index(bes16(face.data + head->second.offset + 50u),
        face.num_glyphs + 1u, {face.data + loca->second.offset, loca->second.size},
        {face.data + glyf->second.offset, glyf->second.size}, out);
}

quantapdf_status collect_subset_glyph(
    ttf_font_face const& face,
    ttf_glyph_index const& index,
    uint16_t glyph,
    size_t depth,
    std::vector<unsigned char>* state,
    std::vector<unsigned char>* included)
{
    if (glyph >= face.num_glyphs || depth > 64u)
        return QUANTAPDF_ERROR_FORMAT;
    if ((*state)[glyph] == 1u)
        return QUANTAPDF_ERROR_FORMAT;
    if ((*state)[glyph] == 2u) {
        (*included)[glyph] = 1u;
        return QUANTAPDF_OK;
    }

    (*state)[glyph] = 1u;
    (*included)[glyph] = 1u;
    auto const program = index.glyph(glyph);
    size_t const length = program.size();
    if (length == 0u) {
        (*state)[glyph] = 2u;
        return QUANTAPDF_OK;
    }
    if (length < 10u) {
        (*state)[glyph] = 0u;
        return QUANTAPDF_ERROR_FORMAT;
    }

    auto const* bytes = program.data();
    int16_t const contours = bes16(bytes);
    if (contours < 0) {
        constexpr uint16_t arg_words = 0x0001u;
        constexpr uint16_t have_scale = 0x0008u;
        constexpr uint16_t more_components = 0x0020u;
        constexpr uint16_t have_xy_scale = 0x0040u;
        constexpr uint16_t have_two_by_two = 0x0080u;
        constexpr uint16_t have_instructions = 0x0100u;
        size_t at = 10u;
        uint16_t flags = 0u;
        do {
            if (at > length || length - at < 4u) {
                (*state)[glyph] = 0u;
                return QUANTAPDF_ERROR_FORMAT;
            }
            flags = be16(bytes + at);
            uint16_t const component = be16(bytes + at + 2u);
            at += 4u;
            quantapdf_status const status = collect_subset_glyph(
                face,
                index,
                component,
                depth + 1u,
                state,
                included);
            if (status != QUANTAPDF_OK) {
                (*state)[glyph] = 0u;
                return status;
            }
            size_t extra = (flags & arg_words) != 0u ? 4u : 2u;
            if ((flags & have_scale) != 0u)
                extra += 2u;
            else if ((flags & have_xy_scale) != 0u)
                extra += 4u;
            else if ((flags & have_two_by_two) != 0u)
                extra += 8u;
            if (extra > length - at) {
                (*state)[glyph] = 0u;
                return QUANTAPDF_ERROR_FORMAT;
            }
            at += extra;
        } while ((flags & more_components) != 0u);

        if ((flags & have_instructions) != 0u) {
            if (at > length || length - at < 2u) {
                (*state)[glyph] = 0u;
                return QUANTAPDF_ERROR_FORMAT;
            }
            uint16_t const instruction_length = be16(bytes + at);
            at += 2u;
            if (instruction_length > length - at) {
                (*state)[glyph] = 0u;
                return QUANTAPDF_ERROR_FORMAT;
            }
        }
    }

    (*state)[glyph] = 2u;
    return QUANTAPDF_OK;
}

uint16_t source_advance(
    ttf_font_face const& face,
    uint16_t glyph)
{
    uint16_t const metric = glyph < face.num_h_metrics
        ? glyph
        : static_cast<uint16_t>(face.num_h_metrics - 1u);
    return be16(
        face.data + face.hmtx_offset +
        static_cast<size_t>(metric) * 4u);
}

int16_t source_lsb(
    ttf_font_face const& face,
    uint16_t glyph)
{
    size_t at;
    if (glyph < face.num_h_metrics) {
        at = face.hmtx_offset + static_cast<size_t>(glyph) * 4u + 2u;
    } else {
        at = face.hmtx_offset +
            static_cast<size_t>(face.num_h_metrics) * 4u +
            static_cast<size_t>(glyph - face.num_h_metrics) * 2u;
    }
    return bes16(face.data + at);
}

std::vector<unsigned char> build_subset_cmap(
    std::map<uint16_t, uint32_t> const& used_glyphs,
    uint16_t glyph_count)
{
    std::map<uint32_t, uint16_t> by_codepoint;
    for (auto const& entry: used_glyphs) {
        if (entry.first < glyph_count && entry.second <= 0x10ffffu)
            by_codepoint.emplace(entry.second, entry.first);
    }

    std::vector<std::pair<uint16_t, uint16_t>> bmp;
    for (auto const& entry: by_codepoint) {
        if (entry.first <= 0xfffeu)
            bmp.emplace_back(
                static_cast<uint16_t>(entry.first), entry.second);
    }

    std::vector<unsigned char> format4;
    size_t const seg_count = bmp.size() + 1u;
    bool const can_format4 =
        seg_count <= 0x7fffu &&
        16u + seg_count * 8u <= 0xffffu;
    if (can_format4) {
        size_t const length = 16u + seg_count * 8u;
        format4.assign(length, 0u);
        put16(format4, 0u, 4u);
        put16(format4, 2u, static_cast<uint16_t>(length));
        put16(format4, 4u, 0u);
        put16(
            format4, 6u,
            static_cast<uint16_t>(seg_count * 2u));
        size_t power = 1u;
        uint16_t selector = 0u;
        while (power * 2u <= seg_count) {
            power *= 2u;
            ++selector;
        }
        put16(
            format4, 8u,
            static_cast<uint16_t>(power * 2u));
        put16(format4, 10u, selector);
        put16(
            format4, 12u,
            static_cast<uint16_t>(seg_count * 2u - power * 2u));

        size_t const end_at = 14u;
        size_t const start_at = end_at + seg_count * 2u + 2u;
        size_t const delta_at = start_at + seg_count * 2u;
        size_t const range_at = delta_at + seg_count * 2u;
        for (size_t i = 0u; i < bmp.size(); ++i) {
            put16(format4, end_at + i * 2u, bmp[i].first);
            put16(format4, start_at + i * 2u, bmp[i].first);
            put16(
                format4,
                delta_at + i * 2u,
                static_cast<uint16_t>(
                    bmp[i].second - bmp[i].first));
        }
        size_t const sentinel = bmp.size();
        put16(format4, end_at + sentinel * 2u, 0xffffu);
        put16(format4, start_at + sentinel * 2u, 0xffffu);
        put16(format4, delta_at + sentinel * 2u, 1u);
        for (size_t i = 0u; i < seg_count; ++i)
            put16(format4, range_at + i * 2u, 0u);
    }

    struct group {
        uint32_t first;
        uint32_t last;
        uint32_t glyph;
    };
    std::vector<group> groups;
    for (auto const& entry: by_codepoint) {
        if (!groups.empty()) {
            group& last = groups.back();
            uint64_t const expected_glyph =
                static_cast<uint64_t>(last.glyph) +
                static_cast<uint64_t>(entry.first - last.first);
            if (entry.first == last.last + 1u &&
                expected_glyph == entry.second) {
                last.last = entry.first;
                continue;
            }
        }
        groups.push_back(
            {entry.first, entry.first, entry.second});
    }

    std::vector<unsigned char> format12;
    format12.reserve(16u + groups.size() * 12u);
    append16(format12, 12u);
    append16(format12, 0u);
    append32(
        format12,
        static_cast<uint32_t>(16u + groups.size() * 12u));
    append32(format12, 0u);
    append32(format12, static_cast<uint32_t>(groups.size()));
    for (auto const& item: groups) {
        append32(format12, item.first);
        append32(format12, item.last);
        append32(format12, item.glyph);
    }

    uint16_t const record_count =
        static_cast<uint16_t>(can_format4 ? 2u : 1u);
    size_t const header_size = 4u + static_cast<size_t>(record_count) * 8u;
    std::vector<unsigned char> cmap(header_size, 0u);
    put16(cmap, 0u, 0u);
    put16(cmap, 2u, record_count);
    size_t offset = header_size;
    size_t record = 0u;
    if (can_format4) {
        put16(cmap, 4u + record * 8u, 3u);
        put16(cmap, 6u + record * 8u, 1u);
        put32(
            cmap, 8u + record * 8u,
            static_cast<uint32_t>(offset));
        cmap.insert(cmap.end(), format4.begin(), format4.end());
        offset += format4.size();
        ++record;
    }
    while ((offset & 3u) != 0u) {
        cmap.push_back(0u);
        ++offset;
    }
    put16(cmap, 4u + record * 8u, 3u);
    put16(cmap, 6u + record * 8u, 10u);
    put32(
        cmap, 8u + record * 8u,
        static_cast<uint32_t>(offset));
    cmap.insert(cmap.end(), format12.begin(), format12.end());
    return cmap;
}

bool copy_subset_safe_table(std::string const& tag)
{
    return tag == "OS/2" || tag == "name" || tag == "cvt " ||
        tag == "fpgm" || tag == "prep" || tag == "gasp";
}

quantapdf_status write_sfnt(uint32_t version,
    const std::map<std::string,std::vector<unsigned char>>& tables,
    std::vector<unsigned char>* out);

quantapdf_status build_subset_sfnt(
    ttf_font_face const& face,
    std::map<uint16_t, uint32_t> const& used_glyphs,
    std::vector<unsigned char>* out,
    ttf_subset_purpose purpose)
{
    std::map<std::string, table_view> source_tables;
    if (!read_table_directory(
            face.data, face.size, &source_tables))
        return QUANTAPDF_ERROR_FORMAT;

    auto const head_it = source_tables.find("head");
    auto const hhea_it = source_tables.find("hhea");
    auto const hmtx_it = source_tables.find("hmtx");
    auto const maxp_it = source_tables.find("maxp");
    auto const loca_it = source_tables.find("loca");
    auto const glyf_it = source_tables.find("glyf");
    if (head_it == source_tables.end() ||
        hhea_it == source_tables.end() ||
        hmtx_it == source_tables.end() ||
        maxp_it == source_tables.end() ||
        loca_it == source_tables.end() ||
        glyf_it == source_tables.end())
        return QUANTAPDF_ERROR_UNSUPPORTED;

    ttf_glyph_index index;
    if (!read_glyph_index(face, source_tables, &index))
        return QUANTAPDF_ERROR_FORMAT;

    std::vector<unsigned char> state(face.num_glyphs, 0u);
    std::vector<unsigned char> included(face.num_glyphs, 0u);
    quantapdf_status status = collect_subset_glyph(
        face,
        index,
        0u,
        0u,
        &state,
        &included);
    if (status != QUANTAPDF_OK)
        return status;
    for (auto const& entry: used_glyphs) {
        if (entry.first >= face.num_glyphs)
            return QUANTAPDF_ERROR_FORMAT;
        status = collect_subset_glyph(
            face,
            index,
            entry.first,
            0u,
            &state,
            &included);
        if (status != QUANTAPDF_OK)
            return status;
    }

    uint16_t max_glyph = 0u;
    for (uint32_t glyph = 0u; glyph < face.num_glyphs; ++glyph) {
        if (included[glyph] != 0u)
            max_glyph = static_cast<uint16_t>(glyph);
    }
    uint16_t const glyph_count =
        static_cast<uint16_t>(max_glyph + 1u);
    if (glyph_count == 0u)
        return QUANTAPDF_ERROR_UNSUPPORTED;

    std::vector<unsigned char> glyf;
    std::vector<uint32_t> loca(
        static_cast<size_t>(glyph_count) + 1u, 0u);
    for (uint32_t glyph = 0u; glyph < glyph_count; ++glyph) {
        loca[glyph] = static_cast<uint32_t>(glyf.size());
        if (included[glyph] == 0u)
            continue;
        auto const program = index.glyph(glyph);
        glyf.insert(glyf.end(), program.begin(), program.end());
        pad4(glyf);
        if (glyf.size() > std::numeric_limits<uint32_t>::max())
            return QUANTAPDF_ERROR_UNSUPPORTED;
    }
    loca[glyph_count] = static_cast<uint32_t>(glyf.size());

    std::vector<unsigned char> loca_table;
    loca_table.reserve(loca.size() * 4u);
    for (uint32_t offset: loca)
        append32(loca_table, offset);

    std::vector<unsigned char> hmtx;
    hmtx.reserve(static_cast<size_t>(glyph_count) * 4u);
    for (uint32_t glyph = 0u; glyph < glyph_count; ++glyph) {
        append16(
            hmtx,
            source_advance(face, static_cast<uint16_t>(glyph)));
        append16(
            hmtx,
            static_cast<uint16_t>(
                source_lsb(face, static_cast<uint16_t>(glyph))));
    }

    std::map<std::string, std::vector<unsigned char>> tables;
    for (auto const& entry: source_tables) {
        if (!copy_subset_safe_table(entry.first))
            continue;
        auto const* begin = face.data + entry.second.offset;
        tables[entry.first] = std::vector<unsigned char>(
            begin, begin + entry.second.size);
    }

    tables["glyf"] = std::move(glyf);
    tables["loca"] = std::move(loca_table);
    tables["hmtx"] = std::move(hmtx);
    if (purpose == ttf_subset_purpose::unicode)
        tables["cmap"] = build_subset_cmap(used_glyphs, glyph_count);

    {
        auto const& source = head_it->second;
        auto const* begin = face.data + source.offset;
        std::vector<unsigned char> head(
            begin, begin + source.size);
        if (head.size() < 54u)
            return QUANTAPDF_ERROR_FORMAT;
        put32(head, 8u, 0u);
        put16(head, 50u, 1u);
        tables["head"] = std::move(head);
    }
    {
        auto const& source = hhea_it->second;
        auto const* begin = face.data + source.offset;
        std::vector<unsigned char> hhea(
            begin, begin + source.size);
        if (hhea.size() < 36u)
            return QUANTAPDF_ERROR_FORMAT;
        put16(hhea, 34u, glyph_count);
        tables["hhea"] = std::move(hhea);
    }
    {
        auto const& source = maxp_it->second;
        auto const* begin = face.data + source.offset;
        std::vector<unsigned char> maxp(
            begin, begin + source.size);
        if (maxp.size() < 6u)
            return QUANTAPDF_ERROR_FORMAT;
        put16(maxp, 4u, glyph_count);
        tables["maxp"] = std::move(maxp);
    }
    {
        std::vector<unsigned char> post(32u, 0u);
        auto const post_it = source_tables.find("post");
        if (post_it != source_tables.end()) {
            size_t const copy =
                std::min<size_t>(32u, post_it->second.size);
            std::memcpy(
                post.data(),
                face.data + post_it->second.offset,
                copy);
        }
        put32(post, 0u, 0x00030000u);
        tables["post"] = std::move(post);
    }

    return write_sfnt(be32(face.data),tables,out);
}

quantapdf_status write_sfnt(uint32_t version,
    const std::map<std::string,std::vector<unsigned char>>& tables,
    std::vector<unsigned char>* out)
{
    if (tables.size() > std::numeric_limits<uint16_t>::max())
        return QUANTAPDF_ERROR_UNSUPPORTED;
    uint16_t const table_count =
        static_cast<uint16_t>(tables.size());
    if (table_count == 0u)
        return QUANTAPDF_ERROR_FORMAT;

    size_t power = 1u;
    uint16_t selector = 0u;
    while (power * 2u <= table_count) {
        power *= 2u;
        ++selector;
    }
    size_t const directory_size =
        12u + static_cast<size_t>(table_count) * 16u;
    out->assign(directory_size, 0u);
    put32(*out, 0u, version);
    put16(*out, 4u, table_count);
    put16(
        *out, 6u,
        static_cast<uint16_t>(power * 16u));
    put16(*out, 8u, selector);
    put16(
        *out, 10u,
        static_cast<uint16_t>(
            static_cast<size_t>(table_count) * 16u -
            power * 16u));

    size_t record_index = 0u;
    size_t head_output_offset = 0u;
    for (auto const& entry: tables) {
        pad4(*out);
        if (out->size() >
            std::numeric_limits<uint32_t>::max())
            return QUANTAPDF_ERROR_UNSUPPORTED;
        uint32_t const offset =
            static_cast<uint32_t>(out->size());
        uint32_t const length =
            static_cast<uint32_t>(entry.second.size());
        uint32_t const checksum =
            checksum_bytes(entry.second);

        size_t const record_at =
            12u + record_index * 16u;
        std::memcpy(
            out->data() + record_at,
            entry.first.data(),
            4u);
        put32(*out, record_at + 4u, checksum);
        put32(*out, record_at + 8u, offset);
        put32(*out, record_at + 12u, length);
        out->insert(
            out->end(),
            entry.second.begin(),
            entry.second.end());
        if (entry.first == "head")
            head_output_offset = offset;
        ++record_index;
    }
    pad4(*out);
    if (head_output_offset == 0u ||
        head_output_offset > out->size() ||
        out->size() - head_output_offset < 12u)
        return QUANTAPDF_ERROR_FORMAT;

    uint32_t const sum = checksum_bytes(*out);
    uint32_t const adjustment = 0xb1b0afbau - sum;
    put32(*out, head_output_offset + 8u, adjustment);
    if (checksum_bytes(*out) != 0xb1b0afbAu)
        return QUANTAPDF_ERROR_BACKEND;
    return QUANTAPDF_OK;
}

} // namespace

quantapdf_status build_outline_font(size_t serial,uint16_t fs_type,uint16_t units,int16_t ascent,int16_t descent,
    std::span<const rebuilt_glyph> glyphs,std::vector<unsigned char>& out)
{
    if(glyphs.empty() || glyphs.size()>=UINT16_MAX)return QUANTAPDF_ERROR_UNSUPPORTED;
    std::map<std::string,std::vector<unsigned char>> tables;
    auto& glyf=tables["glyf"];
    auto& loca=tables["loca"];
    auto& hmtx=tables["hmtx"];
    std::map<uint16_t,uint32_t> unicode;
    // The new glyph zero is empty, including when the original .notdef
    // had instructions or composite references to unrelated glyphs.
    append32(loca,0);
    append32(hmtx,0);
    uint16_t max_points=0,max_contours=0,max_advance=0;
    int left=0,bottom=0,right=0,top=0;
    uint16_t id=0;
    for(const auto& glyph:glyphs) {
        unicode.emplace(++id,glyph.scalar);
        if(glyph.contours.size()>INT16_MAX || glyf.size()>UINT32_MAX)
            return QUANTAPDF_ERROR_UNSUPPORTED;
        append32(loca,static_cast<uint32_t>(glyf.size()));
        append16(hmtx,glyph.advance);
        max_advance=std::max(max_advance,glyph.advance);
        if(glyph.contours.empty()) {
            append16(hmtx,0);
            continue;
        }
        int x0=INT16_MAX,y0=INT16_MAX,x1=INT16_MIN,y1=INT16_MIN;
        size_t count=0;
        for(auto const& contour:glyph.contours) {
            if(contour.empty() || contour.size()>UINT16_MAX-count)return QUANTAPDF_ERROR_UNSUPPORTED;
            count+=contour.size();
            for(auto p:contour) {
                if(!(p.x>=INT16_MIN && p.x<=INT16_MAX && p.y>=INT16_MIN && p.y<=INT16_MAX &&
                     p.x==std::trunc(p.x) && p.y==std::trunc(p.y)))return QUANTAPDF_ERROR_UNSUPPORTED;
                x0=std::min(x0,int(p.x));x1=std::max(x1,int(p.x));
                y0=std::min(y0,int(p.y));y1=std::max(y1,int(p.y));
            }
        }
        left=std::min(left,x0);right=std::max(right,x1);
        bottom=std::min(bottom,y0);top=std::max(top,y1);
        max_points=std::max(max_points,uint16_t(count));
        max_contours=std::max(max_contours,uint16_t(glyph.contours.size()));
        append16(hmtx,uint16_t(x0));
        append16(glyf,uint16_t(glyph.contours.size()));
        for(auto n:{x0,y0,x1,y1})append16(glyf,uint16_t(n));
        size_t end=0;
        for(const auto& contour:glyph.contours) {
            end+=contour.size();
            append16(glyf,uint16_t(end-1u));
        }
        append16(glyf,0); // No instructions.
        for(const auto& contour:glyph.contours)
            for(auto p:contour)glyf.push_back(p.on_curve?1:0);
        for(bool horizontal:{true,false}) {
            int last=0;
            for(const auto& contour:glyph.contours)for(auto p:contour) {
                const int value=int(horizontal?p.x:p.y);
                if(value-last<INT16_MIN || value-last>INT16_MAX)return QUANTAPDF_ERROR_UNSUPPORTED;
                append16(glyf,uint16_t(value-last));
                last=value;
            }
        }
        pad4(glyf);
    }
    if(glyf.size()>UINT32_MAX)return QUANTAPDF_ERROR_UNSUPPORTED;
    append32(loca,static_cast<uint32_t>(glyf.size()));
    const uint16_t n=uint16_t(glyphs.size()+1);
    auto& head=tables["head"];head.resize(54);
    put32(head,0,0x10000);put32(head,4,0x10000);put32(head,12,0x5f0f3cf5);
    // A fixed 1970 epoch avoids copying source dates or asking readers
    // to guess whether an all-zero timestamp used the Unix epoch.
    constexpr uint32_t unix_epoch_in_sfnt_seconds=2082844800u;
    put32(head,24,unix_epoch_in_sfnt_seconds);
    put32(head,32,unix_epoch_in_sfnt_seconds);
    put16(head,18,units);put16(head,36,uint16_t(left));put16(head,38,uint16_t(bottom));
    put16(head,40,uint16_t(right));put16(head,42,uint16_t(top));put16(head,46,8);
    put16(head,48,2);put16(head,50,1);
    auto& hhea=tables["hhea"];hhea.resize(36);
    put32(hhea,0,0x10000);put16(hhea,4,uint16_t(ascent));put16(hhea,6,uint16_t(descent));
    put16(hhea,10,max_advance);put16(hhea,12,uint16_t(left));put16(hhea,16,uint16_t(right));
    put16(hhea,18,1);put16(hhea,34,n);
    auto& maxp=tables["maxp"];maxp.resize(32);
    put32(maxp,0,0x10000);put16(maxp,4,n);put16(maxp,6,max_points);
    put16(maxp,8,max_contours);put16(maxp,14,1);
    auto& post=tables["post"];post.resize(32);put32(post,0,0x30000);
    // Carry the permission field through to the subset. No source table
    // or its vendor metadata is needed for the reconstructed OS/2 record.
    auto& os2=tables["OS/2"];os2.resize(96);
    put16(os2,0,3);put16(os2,2,units/2);put16(os2,4,400);put16(os2,6,5);
    put16(os2,8,fs_type);put16(os2,62,0x40);
    uint16_t first=UINT16_MAX,last=0;
    for(const auto& glyph:glyphs) {
        const auto value=uint16_t(std::min<uint32_t>(glyph.scalar,UINT16_MAX));
        first=std::min(first,value);last=std::max(last,value);
    }
    put16(os2,64,first);put16(os2,66,last);
    put16(os2,68,uint16_t(ascent));put16(os2,70,uint16_t(descent));
    put16(os2,74,uint16_t(std::max(top,int(ascent))));
    put16(os2,76,uint16_t(-std::min(bottom,int(descent))));
    put16(os2,92,32);put16(os2,94,1);
    // Give every subset a distinct PostScript name without carrying over
    // any original name records. ID 6, Windows Unicode BMP, English.
    std::string label="AAAAAA+QuantaPDF";
    for(size_t i=6;i>0;--i,serial/=26)label[i-1]=char('A'+serial%26);
    if(serial)return QUANTAPDF_ERROR_UNSUPPORTED;
    auto& name=tables["name"];
    for(int v:{0,1,18,3,1,0x409,6,int(label.size()*2),0})append16(name,uint16_t(v));
    for(char c:label)append16(name,uint16_t(c));
    tables["cmap"]=build_subset_cmap(unicode,n);
    return write_sfnt(0x10000,tables,&out);
}

uint32_t ttf_glyph_index::offset(size_t i) const
{
    auto const* entry = loca + i * stride;
    return stride == 2u ? 2u * be16(entry) : be32(entry);
}

std::span<unsigned char const> ttf_glyph_index::glyph(size_t gid) const
{
    uint32_t const start = offset(gid);
    return {glyf + start, offset(gid + 1u) - start};
}

quantapdf_status ttf_font_face::parse(unsigned char const* bytes,
    size_t byte_count,ttf_font_face* out,ttf_mapping mapping)
{
    if (bytes == nullptr || out == nullptr || byte_count < 12u)
        return QUANTAPDF_ERROR_FORMAT;
    uint32_t const sfnt = be32(bytes);
    bool const true_type_sfnt =
        sfnt == 0x00010000u || sfnt == 0x74727565u;
    bool const open_type_sfnt = sfnt == 0x4f54544fu;
    if (!true_type_sfnt && (!open_type_sfnt || mapping != ttf_mapping::unicode))
        return QUANTAPDF_ERROR_UNSUPPORTED;
    const bool require_cmap = mapping != ttf_mapping::pdf_cid;

    table_view head;
    table_view hhea;
    table_view hmtx;
    table_view cmap;
    table_view maxp;
    table_view name;
    table_view os2;
    table_view post;
    table_view glyf;
    table_view loca;
    table_view cff;
    table_view cff2;
    if (!find_table(bytes, byte_count, "head", &head) ||
        !find_table(bytes, byte_count, "hhea", &hhea) ||
        !find_table(bytes, byte_count, "hmtx", &hmtx) ||
        !find_table(bytes, byte_count, "cmap", &cmap) ||
        !find_table(bytes, byte_count, "maxp", &maxp) ||
        !find_table(bytes, byte_count, "name", &name) ||
        !find_table(bytes, byte_count, "OS/2", &os2) ||
        !find_table(bytes, byte_count, "post", &post) ||
        !find_table(bytes, byte_count, "glyf", &glyf) ||
        !find_table(bytes, byte_count, "loca", &loca) ||
        !find_table(bytes, byte_count, "CFF ", &cff) ||
        !find_table(bytes, byte_count, "CFF2", &cff2))
        return QUANTAPDF_ERROR_FORMAT;
    if (!head.found || head.size < 54u ||
        !hhea.found || hhea.size < 36u ||
        !hmtx.found || (require_cmap && !cmap.found) ||
        !maxp.found || maxp.size < 6u)
        return QUANTAPDF_ERROR_UNSUPPORTED;

    sfnt_outline_kind outline_kind;
    if (true_type_sfnt) {
        if (!glyf.found || !loca.found || cff.found || cff2.found)
            return QUANTAPDF_ERROR_UNSUPPORTED;
        outline_kind = sfnt_outline_kind::true_type;
    } else {
        if (glyf.found || loca.found || cff.found == cff2.found)
            return QUANTAPDF_ERROR_UNSUPPORTED;
        if (cff.found) {
            if (cff.size < 4u ||
                bytes[cff.offset] != 1u ||
                bytes[cff.offset + 2u] < 4u ||
                bytes[cff.offset + 2u] > cff.size ||
                bytes[cff.offset + 3u] < 1u ||
                bytes[cff.offset + 3u] > 4u)
                return QUANTAPDF_ERROR_FORMAT;
            outline_kind = sfnt_outline_kind::cff;
        } else {
            if (cff2.size < 5u ||
                bytes[cff2.offset] != 2u ||
                bytes[cff2.offset + 2u] < 5u ||
                bytes[cff2.offset + 2u] > cff2.size)
                return QUANTAPDF_ERROR_FORMAT;
            size_t const top_dict_length =
                be16(bytes + cff2.offset + 3u);
            if (top_dict_length >
                cff2.size - bytes[cff2.offset + 2u])
                return QUANTAPDF_ERROR_FORMAT;
            outline_kind = sfnt_outline_kind::cff2;
        }
    }

    ttf_font_face result;
    result.data = bytes;
    result.outline_kind = outline_kind;
    result.size = byte_count;
    result.units_per_em = be16(bytes + head.offset + 18u);
    result.num_glyphs = be16(bytes + maxp.offset + 4u);
    result.num_h_metrics = be16(bytes + hhea.offset + 34u);
    if (result.units_per_em < 16u || result.units_per_em > 16384u ||
        result.num_glyphs == 0u || result.num_h_metrics == 0u ||
        result.num_h_metrics > result.num_glyphs)
        return QUANTAPDF_ERROR_FORMAT;

    size_t const required_hmtx =
        static_cast<size_t>(result.num_h_metrics) * 4u +
        static_cast<size_t>(result.num_glyphs - result.num_h_metrics) * 2u;
    if (hmtx.size < required_hmtx)
        return QUANTAPDF_ERROR_FORMAT;
    result.hmtx_offset = hmtx.offset;
    result.hmtx_size = hmtx.size;

    if (mapping == ttf_mapping::pdf_symbolic) {
        auto const status = select_symbol_cmap(result, cmap);
        if (status != QUANTAPDF_OK) return status;
    } else if (require_cmap && !select_cmap(
            bytes, cmap, mapping, &result.cmap_offset, &result.cmap_size,
            &result.cmap_format))
        return QUANTAPDF_ERROR_UNSUPPORTED;
    if (mapping == ttf_mapping::pdf_winansi) {
        const format4_view view(bytes + result.cmap_offset, result.cmap_size);
        const auto status = view.validate(result.num_glyphs, nullptr);
        if (status != QUANTAPDF_OK) return status;
    }

    result.bbox[0] = bes16(bytes + head.offset + 36u);
    result.bbox[1] = bes16(bytes + head.offset + 38u);
    result.bbox[2] = bes16(bytes + head.offset + 40u);
    result.bbox[3] = bes16(bytes + head.offset + 42u);
    uint16_t const mac_style = be16(bytes + head.offset + 44u);
    int16_t const hhea_ascent = bes16(bytes + hhea.offset + 4u);
    int16_t const hhea_descent = bes16(bytes + hhea.offset + 6u);

    int16_t ascent = hhea_ascent;
    int16_t descent = hhea_descent;
    int16_t cap_height = 0;
    uint16_t fs_selection = 0u;
    uint16_t weight_class = 400u;
    if (os2.found && os2.size >= 78u) {
        result.fs_type = be16(bytes + os2.offset + 8u);
        weight_class = be16(bytes + os2.offset + 4u);
        fs_selection = be16(bytes + os2.offset + 62u);
        int16_t const typo_ascent = bes16(bytes + os2.offset + 68u);
        int16_t const typo_descent = bes16(bytes + os2.offset + 70u);
        if (typo_ascent != 0)
            ascent = typo_ascent;
        if (typo_descent != 0)
            descent = typo_descent;
        uint16_t const version = be16(bytes + os2.offset);
        if (version >= 2u && os2.size >= 90u)
            cap_height = bes16(bytes + os2.offset + 88u);
    }
    result.ascent =
        static_cast<double>(ascent) * 1000.0 / result.units_per_em;
    result.descent =
        static_cast<double>(descent) * 1000.0 / result.units_per_em;
    result.cap_height = cap_height != 0
        ? static_cast<double>(cap_height) * 1000.0 / result.units_per_em
        : result.ascent * 0.7;

    if (post.found) result.post_table = {bytes + post.offset, post.size};
    if (post.found && post.size >= 12u) {
        result.italic_angle =
            static_cast<double>(bes32(bytes + post.offset + 4u)) / 65536.0;
        if (post.size >= 16u && be32(bytes + post.offset + 12u) != 0u)
            result.flags |= 1;
    }
    if ((mac_style & 2u) != 0u || (fs_selection & 1u) != 0u ||
        result.italic_angle != 0.0)
        result.flags |= 64;
    result.stem_v = weight_class >= 700u ? 120.0 : 80.0;
    result.postscript_name = extract_postscript_name(bytes, name);

    *out = std::move(result);
    return QUANTAPDF_OK;
}

quantapdf_status ttf_font_face::from_outline_tables(
    std::span<const unsigned char> head, std::span<const unsigned char> maxp,
    std::span<const unsigned char> cmap, std::span<const unsigned char> loca,
    std::span<const unsigned char> glyf, ttf_font_face* out)
{
    if(head.size()<54u || maxp.size()<6u)return QUANTAPDF_ERROR_FORMAT;
    ttf_font_face result;
    result.units_per_em=be16(head.data()+18u);
    result.num_glyphs=be16(maxp.data()+4u);
    if(result.units_per_em<16u || result.units_per_em>16384u || !result.num_glyphs ||
       !validate_glyph_index(bes16(head.data()+50u),result.num_glyphs+1u,loca,glyf,&result.index))
        return QUANTAPDF_ERROR_FORMAT;
    result.data=cmap.data();
    result.size=cmap.size();
    if(!select_cmap(result.data,{0u,cmap.size(),true},ttf_mapping::unicode,
                    &result.cmap_offset,&result.cmap_size,&result.cmap_format))
        return QUANTAPDF_ERROR_UNSUPPORTED;
    *out=std::move(result);
    return QUANTAPDF_OK;
}

uint16_t ttf_font_face::glyph_for(uint32_t codepoint) const
{
    if (!cmap_size || cmap_offset > size || cmap_size > size - cmap_offset)
        return 0u;
    auto const* sub = data + cmap_offset;
    uint16_t glyph = 0u;
    codepoint |= symbol_prefix;
    if (cmap_format == 0u) {
        if (codepoint <= 255u) glyph = sub[6u + codepoint];
    } else if (cmap_format == 6u) {
        uint32_t const first = be16(sub + 6u);
        if (codepoint >= first && codepoint - first < be16(sub + 8u))
            glyph = be16(sub + 10u + 2u*(codepoint - first));
    } else if (cmap_format == 4u) {
        glyph = glyph_format4(sub, cmap_size, codepoint);
    } else {
        glyph = glyph_format12(sub, cmap_size, codepoint);
    }
    return glyph < num_glyphs ? glyph : 0u;
}

quantapdf_status ttf_font_face::post_glyphs(std::map<std::string_view,uint16_t>& wanted) const
{
    if (post_table.empty()) return QUANTAPDF_ERROR_UNSUPPORTED;
    if (post_table.size() < 32u) return QUANTAPDF_ERROR_FORMAT;
    auto const* table = post_table.data();
    uint32_t const version = be32(table);
    bool const standard = version == 0x00010000u;
    size_t const standard_count = standard_post_names.size();
    // A v2 font may reuse or reorder Pascal strings. Hold only views for
    // this pass, bounded by the 16-bit name indices in the font program.
    std::vector<std::string_view> custom;
    if (standard) {
        if (num_glyphs != standard_count) return QUANTAPDF_ERROR_FORMAT;
    } else if (version == 0x00020000u) {
        size_t pos = 34u + 2u*num_glyphs;
        if (pos > post_table.size() || be16(table + 32u) != num_glyphs)
            return QUANTAPDF_ERROR_FORMAT;
        size_t highest = 0u;
        for (size_t i=0u; i<num_glyphs; ++i)
            highest = std::max<size_t>(highest, be16(table + 34u + 2u*i));
        if (highest >= standard_count) {
            size_t const count = highest - standard_count + 1u;
            if (count > post_table.size() - pos) return QUANTAPDF_ERROR_FORMAT;
            custom.reserve(count);
            for (size_t i=0u; i<count; ++i) {
                if (pos == post_table.size()) return QUANTAPDF_ERROR_FORMAT;
                size_t const length = table[pos++];
                if (length > post_table.size() - pos) return QUANTAPDF_ERROR_FORMAT;
                custom.emplace_back(reinterpret_cast<char const*>(table + pos), length);
                pos += length;
            }
        }
    } else return QUANTAPDF_ERROR_UNSUPPORTED;

    // O(G log W) for G glyphs and at most W=256 requested byte names.
    for (uint16_t gid=1u; gid<num_glyphs; ++gid) {
        size_t const id = standard ? gid : be16(table + 34u + 2u*gid);
        if (id == 0u) continue;
        auto const name = id < standard_count ? standard_post_names[id] : custom[id-standard_count];
        if (auto it=wanted.find(name); it!=wanted.end()) {
            if (it->second != 0u) return QUANTAPDF_ERROR_FORMAT;
            it->second = gid;
        }
    }
    return QUANTAPDF_OK;
}

int ttf_font_face::width_for(uint16_t glyph) const
{
    if (glyph >= num_glyphs || hmtx_offset > size ||
        hmtx_size > size - hmtx_offset)
        return 0;
    uint16_t const metric =
        glyph < num_h_metrics ? glyph : static_cast<uint16_t>(num_h_metrics - 1u);
    size_t const at = hmtx_offset + static_cast<size_t>(metric) * 4u;
    if (at > size || size - at < 2u)
        return 0;
    uint16_t const advance = be16(data + at);
    return static_cast<int>(
        (static_cast<uint64_t>(advance) * 1000u + units_per_em / 2u) /
        units_per_em);
}


namespace {
struct outline_failure { quantapdf_status status; };
void outline_require(bool ok,quantapdf_status status=QUANTAPDF_ERROR_FORMAT)
{ if(!ok)throw outline_failure{status}; }
void decode_outline(ttf_font_face const& face,ttf_glyph_index const& index,
    uint16_t glyph,unsigned depth,
    std::vector<uint16_t>& active,size_t& points,size_t& visits,size_t cap,
    std::array<double,6> const& matrix,std::vector<ttf_outline_contour>& out)
{
    outline_require(++visits<=128u,QUANTAPDF_ERROR_UNSUPPORTED);
    outline_require(glyph<face.num_glyphs);
    outline_require(depth<16u && active.size()<16u,QUANTAPDF_ERROR_UNSUPPORTED);
    outline_require(std::find(active.begin(),active.end(),glyph)==active.end());
    const auto program=index.glyph(glyph);
    if(program.empty())return;
    const size_t size=program.size();
    outline_require(size>=10u);
    auto b=program.data();
    size_t at=10u;
    auto byte=[&]() {outline_require(at<size);return b[at++];};
    auto word=[&]() {outline_require(at<=size && size-at>=2u);
        const uint16_t value=be16(b+at);at+=2u;return value;};
    auto signed_word=[&]() {return static_cast<int16_t>(word());};
    const int contours=bes16(b);
    active.push_back(glyph);
    if(contours>=0) {
        outline_require(contours<=128,QUANTAPDF_ERROR_UNSUPPORTED);
        std::vector<uint16_t> ends;
        for(int i=0;i<contours;++i) {
            const uint16_t last=word();
            outline_require(ends.empty() || last>ends.back());ends.push_back(last);
        }
        const size_t n=ends.empty()?0u:static_cast<size_t>(ends.back())+1u;
        outline_require(n<=cap-points,QUANTAPDF_ERROR_UNSUPPORTED);points+=n;
        const size_t instructions=word();outline_require(instructions<=size-at);at+=instructions;
        std::vector<unsigned char> flags;flags.reserve(n);
        while(flags.size()<n) {
            const unsigned char flag=byte();outline_require((flag&0x80u)==0u);
            size_t repeat=1u;if((flag&8u)!=0u)repeat+=byte();
            outline_require(repeat<=n-flags.size());flags.insert(flags.end(),repeat,flag);
        }
        std::vector<double> xs(n),ys(n);
        for(unsigned axis=0u;axis<2u;++axis) {
            int32_t value=0;
            for(size_t i=0u;i<n;++i) {
                const unsigned short_bit=axis==0u?2u:4u,same_bit=axis==0u?16u:32u;
                int delta=0;
                if((flags[i]&short_bit)!=0u) {delta=byte();if((flags[i]&same_bit)==0u)delta=-delta;}
                else if((flags[i]&same_bit)==0u)delta=signed_word();
                value+=delta;outline_require(value>=-32768 && value<=32767);
                (axis==0u?xs:ys)[i]=value;
            }
        }
        size_t first=0u;
        for(uint16_t last:ends) {
            ttf_outline_contour contour;
            contour.reserve(static_cast<size_t>(last)+1u-first);
            for(size_t i=first;i<=last;++i) {
                const double x=matrix[0]*xs[i]+matrix[2]*ys[i]+matrix[4];
                const double y=matrix[1]*xs[i]+matrix[3]*ys[i]+matrix[5];
                outline_require(std::isfinite(x)&&std::isfinite(y)&&
                    std::abs(x)<=1000000.0&&std::abs(y)<=1000000.0,
                    QUANTAPDF_ERROR_UNSUPPORTED);
                contour.push_back({x,y,(flags[i]&1u)!=0u});
            }
            out.push_back(std::move(contour));first=static_cast<size_t>(last)+1u;
        }
    } else {
        outline_require(contours==-1);
        uint16_t flags=0u;unsigned components=0u;bool instructions=false;
        do {
            outline_require(++components<=32u,QUANTAPDF_ERROR_UNSUPPORTED);
            flags=word();const uint16_t component=word();
            outline_require((flags&2u)!=0u &&
                (flags&0xe010u)==0u && (flags&0x1800u)!=0x1800u,
                QUANTAPDF_ERROR_UNSUPPORTED);
            /* Unhinted geometry keeps fractional component offsets. The
             * ROUND_XY_TO_GRID device hint applies only to grid fitting. */
            double x=0,y=0;
            if((flags&1u)!=0u) {x=signed_word();y=signed_word();}
            else {x=static_cast<int8_t>(byte());y=static_cast<int8_t>(byte());}
            std::array<double,6> local={1,0,0,1,x,y};
            const unsigned transforms=((flags&8u)!=0u?1u:0u)+((flags&64u)!=0u?1u:0u)+((flags&128u)!=0u?1u:0u);
            outline_require(transforms<=1u);
            auto f2dot14=[&]() {return static_cast<double>(signed_word())/16384.0;};
            if((flags&8u)!=0u)local[0]=local[3]=f2dot14();
            else if((flags&64u)!=0u) {local[0]=f2dot14();local[3]=f2dot14();}
            else if((flags&128u)!=0u) {local[0]=f2dot14();local[1]=f2dot14();local[2]=f2dot14();local[3]=f2dot14();}
            if((flags&0x800u)!=0u) {
                local[4]=local[0]*x+local[2]*y;local[5]=local[1]*x+local[3]*y;
            } else if(transforms!=0u && (x!=0.0 || y!=0.0))
                outline_require((flags&0x1000u)!=0u,QUANTAPDF_ERROR_UNSUPPORTED);
            std::array<double,6> m={
                matrix[0]*local[0]+matrix[2]*local[1],matrix[1]*local[0]+matrix[3]*local[1],
                matrix[0]*local[2]+matrix[2]*local[3],matrix[1]*local[2]+matrix[3]*local[3],
                matrix[0]*local[4]+matrix[2]*local[5]+matrix[4],
                matrix[1]*local[4]+matrix[3]*local[5]+matrix[5]};
            decode_outline(face,index,component,depth+1u,active,points,visits,cap,m,out);
            instructions=instructions || (flags&0x100u)!=0u;
        } while((flags&32u)!=0u);
        if(instructions) {const size_t n=word();outline_require(n<=size-at);at+=n;}
    }
    active.pop_back();
}
}
quantapdf_status ttf_font_face::outline_for(uint16_t glyph,
    std::vector<ttf_outline_contour> *out,size_t max_points)
{
    if(out==nullptr)return QUANTAPDF_ERROR_ARGUMENT;
    out->clear();
    if(outline_kind!=sfnt_outline_kind::true_type || max_points==0u || max_points>8192u)
        return QUANTAPDF_ERROR_UNSUPPORTED;
    try {
        if(!index.loca) {
            std::map<std::string,table_view> tables;
            if(!read_table_directory(data,size,&tables))return QUANTAPDF_ERROR_FORMAT;
            if(tables.count("fvar") || tables.count("gvar"))return QUANTAPDF_ERROR_UNSUPPORTED;
            if(!read_glyph_index(*this,tables,&index))return QUANTAPDF_ERROR_FORMAT;
        }
        std::vector<uint16_t> active;size_t points=0u,visits=0u;
        std::vector<ttf_outline_contour> result;
        decode_outline(*this,index,glyph,0u,active,points,visits,max_points,
            std::array<double,6>{1,0,0,1,0,0},result);
        *out=std::move(result);return QUANTAPDF_OK;
    } catch(outline_failure const& e) {return e.status;}
      catch(std::bad_alloc const&) {return QUANTAPDF_ERROR_NOMEM;}
      catch(std::length_error const&) {return QUANTAPDF_ERROR_UNSUPPORTED;}
      catch(...) {return QUANTAPDF_ERROR_FORMAT;}
}

quantapdf_status subset_true_type_font(
    ttf_font_face const& face,
    std::map<uint16_t, uint32_t> const& used_glyphs,
    std::vector<unsigned char>* out_font,
    ttf_subset_purpose purpose)
{
    if (out_font == nullptr)
        return QUANTAPDF_ERROR_ARGUMENT;
    if (face.outline_kind != sfnt_outline_kind::true_type)
        return QUANTAPDF_ERROR_UNSUPPORTED;
    out_font->clear();
    if (purpose != ttf_subset_purpose::unicode &&
        purpose != ttf_subset_purpose::cid_font_file2)
        return QUANTAPDF_ERROR_ARGUMENT;
    try {
        return build_subset_sfnt(face, used_glyphs, out_font, purpose);
    } catch (std::bad_alloc const&) {
        out_font->clear();
        return QUANTAPDF_ERROR_NOMEM;
    } catch (...) {
        out_font->clear();
        return QUANTAPDF_ERROR_BACKEND;
    }
}

quantapdf_status decode_utf8_codepoints(
    char const* text,
    std::vector<uint32_t>* out)
{
    if (text == nullptr || out == nullptr)
        return QUANTAPDF_ERROR_ARGUMENT;
    out->clear();
    auto cursor = reinterpret_cast<unsigned char const*>(text);
    try {
        while (*cursor != 0u) {
            uint32_t codepoint;
            size_t count;
            if (*cursor < 0x80u) {
                codepoint = *cursor;
                count = 1u;
            } else if (*cursor >= 0xc2u && *cursor <= 0xdfu) {
                codepoint = *cursor & 0x1fu;
                count = 2u;
            } else if (*cursor >= 0xe0u && *cursor <= 0xefu) {
                codepoint = *cursor & 0x0fu;
                count = 3u;
            } else if (*cursor >= 0xf0u && *cursor <= 0xf4u) {
                codepoint = *cursor & 0x07u;
                count = 4u;
            } else {
                return QUANTAPDF_ERROR_FORMAT;
            }
            for (size_t i = 1u; i < count; ++i) {
                if (cursor[i] == 0u || (cursor[i] & 0xc0u) != 0x80u)
                    return QUANTAPDF_ERROR_FORMAT;
                codepoint =
                    (codepoint << 6u) | (cursor[i] & 0x3fu);
            }
            if ((count == 2u && codepoint < 0x80u) ||
                (count == 3u && codepoint < 0x800u) ||
                (count == 4u && codepoint < 0x10000u) ||
                (codepoint >= 0xd800u && codepoint <= 0xdfffu) ||
                codepoint > 0x10ffffu)
                return QUANTAPDF_ERROR_FORMAT;
            out->push_back(codepoint);
            cursor += count;
        }
        return QUANTAPDF_OK;
    } catch (std::bad_alloc const&) {
        out->clear();
        return QUANTAPDF_ERROR_NOMEM;
    }
}

} // namespace quantapdf::detail

extern "C" quantapdf_status quantapdf_ttf_validate(
    unsigned char const* data,
    size_t size)
{
    try {
        quantapdf::detail::ttf_font_face face;
        return quantapdf::detail::ttf_font_face::parse(data, size, &face);
    } catch (std::bad_alloc const&) {
        return QUANTAPDF_ERROR_NOMEM;
    } catch (...) {
        return QUANTAPDF_ERROR_BACKEND;
    }
}

extern "C" quantapdf_status quantapdf_ttf_validate_text(
    unsigned char const* data,
    size_t size,
    char const* text_utf8)
{
    try {
        quantapdf::detail::ttf_font_face face;
        quantapdf_status status =
            quantapdf::detail::ttf_font_face::parse(data, size, &face);
        if (status != QUANTAPDF_OK)
            return status;
        std::vector<uint32_t> codepoints;
        status =
            quantapdf::detail::decode_utf8_codepoints(text_utf8, &codepoints);
        if (status != QUANTAPDF_OK)
            return status;
        for (uint32_t cp: codepoints) {
            if (cp == '\n' || cp == '\r' || cp == '\t')
                continue;
            if (cp < 0x20u)
                return QUANTAPDF_ERROR_FORMAT;
            uint32_t const mapped = cp == '\t' ? 0x20u : cp;
            if (face.glyph_for(mapped) == 0u)
                return QUANTAPDF_ERROR_FORMAT;
        }
        return QUANTAPDF_OK;
    } catch (std::bad_alloc const&) {
        return QUANTAPDF_ERROR_NOMEM;
    } catch (...) {
        return QUANTAPDF_ERROR_BACKEND;
    }
}


extern "C" quantapdf_status quantapdf_ttf_glyph_count(
    unsigned char const* data,
    size_t size,
    uint32_t* out_glyph_count)
{
    if (out_glyph_count == nullptr)
        return QUANTAPDF_ERROR_ARGUMENT;
    *out_glyph_count = 0u;
    try {
        quantapdf::detail::ttf_font_face face;
        quantapdf_status const status =
            quantapdf::detail::ttf_font_face::parse(data, size, &face);
        if (status != QUANTAPDF_OK)
            return status;
        *out_glyph_count = face.num_glyphs;
        return QUANTAPDF_OK;
    } catch (std::bad_alloc const&) {
        return QUANTAPDF_ERROR_NOMEM;
    } catch (...) {
        return QUANTAPDF_ERROR_BACKEND;
    }
}

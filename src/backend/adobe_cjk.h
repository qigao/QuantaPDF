#ifndef QUANTAPDF_ADOBE_CJK_H
#define QUANTAPDF_ADOBE_CJK_H

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <span>
#include <string_view>

namespace quantapdf::detail::adobe_cjk {

struct collection {
    std::string_view ordering,ucs2;
    std::span<const uint32_t> scalars,sequences;
    std::span<const uint32_t> unicode(unsigned cid) const
    {
        if(cid>=scalars.size())return {};
        const auto value=scalars[cid];
        if(value<0x110000u)return scalars.subspan(cid,1u);
        const auto offset=value-0x110000u;
        return sequences.subspan(offset+1u,sequences[offset]);
    }
};

struct space { std::string_view low,high; };
struct cid_range { uint32_t first,last; uint16_t cid; };
struct encoding {
    std::string_view name;
    const collection *owner;
    std::span<const space> spaces;
    std::span<const uint16_t,1024> index;
    std::span<const cid_range> wide;
    uint16_t control_notdef;
    unsigned lookup(unsigned code) const;
};

#include "adobe_cjk_data.inc"

inline const encoding* find(std::string_view name)
{
    for(const auto& map:encodings)if(map.name==name)return &map;
    return nullptr;
}

// The caller has already delimited a complete code using this map's
// code space. CID 0 marks holes in the generated tables. Four-byte
// ranges are sparse and sorted separately from the dense BMP table.
inline unsigned encoding::lookup(unsigned code) const
{
    constexpr auto width=std::size(blocks[0]);
    if(code<65536u)return blocks[index[code/width]][code%width];
    auto it=std::lower_bound(wide.begin(),wide.end(),code,
        [](const cid_range& range,unsigned value){return range.last<value;});
    if(it==wide.end() || code<it->first)return 0;
    return it->cid+(code-it->first);
}

}
#endif

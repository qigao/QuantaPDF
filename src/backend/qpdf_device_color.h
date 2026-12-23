#ifndef QUANTAPDF_QPDF_DEVICE_COLOR_H
#define QUANTAPDF_QPDF_DEVICE_COLOR_H

#include <quantapdf/quantapdf.h>
#include <qpdf/QPDFObjectHandle.hh>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <set>
#include <span>
#include <string>
#include <string_view>

namespace quantapdf::detail {

// The active device space determines the arity of the next SC/sc. Store
// the resulting RGB components at full precision until a paint needs bytes.
enum class device_space : unsigned { unknown=0,gray=1,rgb=3,cmyk=4 };

constexpr bool fill_color_operator(std::string_view op)
{
    return op=="g" || op=="rg" || op=="k" || op=="cs" || op=="sc" || op=="scn";
}

constexpr bool stroke_color_operator(std::string_view op)
{
    return op=="G" || op=="RG" || op=="K" || op=="CS" || op=="SC" || op=="SCN";
}

inline device_space device_space_of(const QPDFObjectHandle& value)
{
    if(value.isNameAndEquals("/DeviceGray"))return device_space::gray;
    if(value.isNameAndEquals("/DeviceRGB"))return device_space::rgb;
    if(value.isNameAndEquals("/DeviceCMYK"))return device_space::cmyk;
    return device_space::unknown;
}

// Resolve resource aliases only. The consumer decides whether it can use
// the resulting space (e.g. images also handle Indexed arrays).
inline quantapdf_status resolve_color_space(QPDFObjectHandle& value,QPDFObjectHandle resources)
{
    std::set<std::string> seen;
    while(value.isName() && device_space_of(value)==device_space::unknown &&
          !value.isNameAndEquals("/Pattern")) {
        const auto name=value.getName();
        if(seen.size()>=16u || !seen.insert(name).second)return QUANTAPDF_ERROR_FORMAT;
        auto spaces=resources.getKeyIfDict("/ColorSpace");
        if(!spaces.isDictionary())return QUANTAPDF_ERROR_UNSUPPORTED;
        value=spaces.getKey(name);
        if(value.isNull())return QUANTAPDF_ERROR_UNSUPPORTED;
    }
    return QUANTAPDF_OK;
}

inline bool has_default_cmyk(QPDFObjectHandle resources)
{
    return resources.isDictionary() &&
        !resources.getKey("/ColorSpace").getKeyIfDict("/DefaultCMYK").isNull();
}

constexpr double cmyk_channel(double ink,double black,double maximum)
{
    return maximum-std::min(maximum,ink+black);
}

constexpr std::array<double,3> cmyk_rgb(double c,double m,double y,double k)
{
    return {cmyk_channel(c,k,1.0),cmyk_channel(m,k,1.0),cmyk_channel(y,k,1.0)};
}

struct device_color {
    device_space space=device_space::gray;
    std::array<double,3> rgb{};

    void set(device_space selected,const std::array<double,4>& components)
    {
        space=selected;
        if(space==device_space::gray)rgb.fill(components[0]);
        else if(space==device_space::rgb)rgb={components[0],components[1],components[2]};
        else if(space==device_space::cmyk)rgb=cmyk_rgb(components[0],components[1],components[2],components[3]);
    }

    uint32_t argb() const
    {
        const auto byte=[](double value) {return static_cast<uint32_t>(value*255.0+0.5);};
        return UINT32_C(0xff000000)|(byte(rgb[0])<<16u)|(byte(rgb[1])<<8u)|byte(rgb[2]);
    }
};

// Structured text and image observations consume only the nonstroking
// color. A special space stays unknown until a device color replaces it.
inline quantapdf_status observe_fill(device_color& fill,QPDFObjectHandle resources,
    std::string_view op,std::span<const QPDFObjectHandle> args)
{
    auto space=fill.space;
    if(op=="cs") {
        if(args.size()!=1u || !args[0].isName())return QUANTAPDF_ERROR_FORMAT;
        auto name=args[0];
        const auto status=resolve_color_space(name,resources);
        if(status!=QUANTAPDF_OK)return status;
        space=device_space_of(name);
    } else if(op=="g")space=device_space::gray;
    else if(op=="rg")space=device_space::rgb;
    else if(op=="k")space=device_space::cmyk;
    if(space==device_space::cmyk && has_default_cmyk(resources))return QUANTAPDF_ERROR_UNSUPPORTED;
    if(op=="cs") {
        fill={space,{}};
        return QUANTAPDF_OK;
    }
    if(space==device_space::unknown)
        return !args.empty() && args.size()<=32u?QUANTAPDF_OK:QUANTAPDF_ERROR_FORMAT;
    if(args.size()!=static_cast<size_t>(space))return QUANTAPDF_ERROR_FORMAT;
    std::array<double,4> components{};
    for(size_t i=0;i<args.size();++i) {
        if(!args[i].isNumber())return QUANTAPDF_ERROR_FORMAT;
        const double n=args[i].getNumericValue();
        if(!std::isfinite(n))return QUANTAPDF_ERROR_FORMAT;
        components[i]=std::clamp(n,0.0,1.0);
    }
    fill.set(space,components);
    return QUANTAPDF_OK;
}

}
#endif

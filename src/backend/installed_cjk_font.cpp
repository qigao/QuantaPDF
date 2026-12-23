#include "installed_cjk_font.h"

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstring>

namespace quantapdf::detail {
namespace {
struct selection {
    HDC dc=CreateCompatibleDC(nullptr);
    HFONT font=nullptr;
    HGDIOBJ previous=nullptr;
    selection()=default;
    selection(const selection&)=delete;
    selection& operator=(const selection&)=delete;
    ~selection()
    {
        if(previous && previous!=HGDI_ERROR)SelectObject(dc,previous);
        if(font)DeleteObject(font);
        if(dc)DeleteDC(dc);
    }
};

DWORD tag(const char *name)
{
    DWORD value;
    std::memcpy(&value,name,4u);
    return value;
}

// GDI can return a localized spelling for the requested English name.
// Verify family or typographic family in the physical face, never a prefix.
quantapdf_status matches_family(HDC dc,const wchar_t *family,bool& match)
{
    const auto id=tag("name");
    const auto size=GetFontData(dc,id,0,nullptr,0);
    if(size==GDI_ERROR)return QUANTAPDF_ERROR_BACKEND;
    if(size>1024u*1024u)return QUANTAPDF_ERROR_UNSUPPORTED;
    if(size<6u)return QUANTAPDF_ERROR_FORMAT;
    std::vector<unsigned char> data(size);
    if(GetFontData(dc,id,0,data.data(),size)!=size)return QUANTAPDF_ERROR_BACKEND;
    const auto read=[&](size_t p)->size_t {return (data[p]<<8u)|data[p+1u];};
    const auto count=read(2),base=read(4);
    if(count>(size-6u)/12u || base>size)return QUANTAPDF_ERROR_FORMAT;
    for(size_t i=0;i<count;++i) {
        const auto p=6u+12u*i;
        const auto platform=read(p),kind=read(p+6u);
        if((platform!=0 && platform!=3) || (kind!=1 && kind!=16))continue;
        const auto n=read(p+8u),start=base+read(p+10u);
        if(start>size || n>size-start || n%2u)return QUANTAPDF_ERROR_FORMAT;
        if(!n || n/2u>=LF_FACESIZE)continue;
        wchar_t candidate[LF_FACESIZE];
        for(size_t k=0;k<n;k+=2u)candidate[k/2u]=static_cast<wchar_t>(read(start+k));
        if(CompareStringOrdinal(candidate,static_cast<int>(n/2u),family,-1,TRUE)==CSTR_EQUAL) {
            match=true;
            break;
        }
    }
    return QUANTAPDF_OK;
}
}

quantapdf_status installed_cjk_fonts::find(std::string_view family,bool bold,ttf_font_face*& face)
{
    face=nullptr;
    if(family.empty() || family.size()>4u*(LF_FACESIZE-1u) || family.front()=='@' ||
       std::any_of(family.begin(),family.end(),[](unsigned char c) {
           return c<32 || c==127 || c=='/' || c=='\\' || c==':';
       }))return QUANTAPDF_OK;
    auto key=std::make_pair(std::string(family),bold);
    auto it=assets.find(key);
    if(it!=assets.end()) {
        if(it->second.face.data)face=&it->second.face;
        return QUANTAPDF_OK;
    }
    if(assets.size()>=32u)return QUANTAPDF_ERROR_UNSUPPORTED;
    auto& entry=assets.try_emplace(std::move(key)).first->second;
    LOGFONTW request{};
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,family.data(),static_cast<int>(family.size()),
                            request.lfFaceName,LF_FACESIZE-1))return QUANTAPDF_OK;
    request.lfHeight=-16;
    request.lfWeight=bold?FW_BOLD:FW_NORMAL;
    request.lfCharSet=DEFAULT_CHARSET;
    request.lfOutPrecision=OUT_TT_ONLY_PRECIS;
    selection selected;
    if(!selected.dc)return QUANTAPDF_ERROR_BACKEND;
    selected.font=CreateFontIndirectW(&request);
    if(!selected.font)return QUANTAPDF_ERROR_BACKEND;
    selected.previous=SelectObject(selected.dc,selected.font);
    if(!selected.previous || selected.previous==HGDI_ERROR)return QUANTAPDF_ERROR_BACKEND;
    wchar_t actual[LF_FACESIZE]{};
    if(!GetTextFaceW(selected.dc,LF_FACESIZE,actual))return QUANTAPDF_ERROR_BACKEND;
    // GDI may silently select an unrelated face for an unknown family.
    if(CompareStringOrdinal(actual,-1,request.lfFaceName,-1,TRUE)!=CSTR_EQUAL) {
        bool match=false;
        const auto status=matches_family(selected.dc,request.lfFaceName,match);
        if(status!=QUANTAPDF_OK || !match)return status;
    }
    // Asking for each selected table keeps TTC offsets and other members
    // out of the parser. Only static quadratic outlines are eligible.
    if(GetFontData(selected.dc,tag("fvar"),0,nullptr,0)!=GDI_ERROR ||
       GetFontData(selected.dc,tag("glyf"),0,nullptr,0)==GDI_ERROR)return QUANTAPDF_OK;
    constexpr const char *names[]={"head","maxp","cmap","loca","glyf"};
    auto& tables=entry.tables;
    for(size_t i=0;i<tables.size();++i) {
        const auto id=tag(names[i]);
        const auto length=GetFontData(selected.dc,id,0,nullptr,0);
        if(length==GDI_ERROR)return QUANTAPDF_ERROR_BACKEND;
        if(!length)return QUANTAPDF_ERROR_FORMAT;
        if(length>remaining)return QUANTAPDF_ERROR_UNSUPPORTED;
        remaining-=length;
        tables[i].resize(length);
        if(GetFontData(selected.dc,id,0,tables[i].data(),length)!=length)
            return QUANTAPDF_ERROR_BACKEND;
    }
    auto status=ttf_font_face::from_outline_tables(tables[0],tables[1],tables[2],tables[3],tables[4],&entry.face);
    if(status==QUANTAPDF_OK) {
        // Lack of embedding permission never disables local rendering.
        unsigned char flags[2]{};
        auto os2=tag("OS/2");
        auto length=GetFontData(selected.dc,os2,0,nullptr,0);
        if(length!=GDI_ERROR && length>=78u &&
           GetFontData(selected.dc,os2,8,flags,sizeof(flags))==sizeof(flags))
            entry.face.fs_type=uint16_t(flags[0]*256u+flags[1]);
        face=&entry.face;
    }
    return status;
}
}

#ifndef QUANTAPDF_INSTALLED_CJK_FONT_H
#define QUANTAPDF_INSTALLED_CJK_FONT_H

#include "ttf_font.h"
#include <array>

namespace quantapdf::detail {

// A projection owns both the selected table storage and the faces borrowing
// it. No PDF name is interpreted as a path or registered with the OS.
class installed_cjk_fonts {
    struct asset {
        std::array<std::vector<unsigned char>,5> tables;
        ttf_font_face face;
    };
    std::map<std::pair<std::string,bool>,asset> assets;
    size_t remaining=64u*1024u*1024u;
public:
    // Success with no face means that the family has no eligible installed
    // TrueType face. A read/parse failure is terminal for this projection.
    quantapdf_status find(std::string_view family,bool bold,ttf_font_face*& face);
};

}
#endif

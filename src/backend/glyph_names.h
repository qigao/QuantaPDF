#ifndef QUANTAPDF_BACKEND_GLYPH_NAMES_H
#define QUANTAPDF_BACKEND_GLYPH_NAMES_H

#include <array>
#include <cstdint>
#include <string_view>

namespace quantapdf::detail {

// PDF Annex D Latin names, Unicode values and standard TrueType post
// indices. Keep encoded bytes, Unicode and font-specific GIDs distinct.
struct glyph_name {
    std::string_view name;
    uint16_t scalar;
    uint16_t post_index = 0;
};

// Positions 32..255 are indexed by the canonical WinAnsi byte. Aliases
// (e.g. 160 for space) are resolved by the PDF encoding before lookup.
inline constexpr glyph_name latin_glyphs[] = {
    {"space",32},{"exclam",33},{"quotedbl",34},{"numbersign",35},
    {"dollar",36},{"percent",37},{"ampersand",38},{"quotesingle",39},
    {"parenleft",40},{"parenright",41},{"asterisk",42},{"plus",43},
    {"comma",44},{"hyphen",45},{"period",46},{"slash",47},
    {"zero",48},{"one",49},{"two",50},{"three",51},{"four",52},
    {"five",53},{"six",54},{"seven",55},{"eight",56},{"nine",57},
    {"colon",58},{"semicolon",59},{"less",60},{"equal",61},{"greater",62},{"question",63},
    {"at",64},{"A",65},{"B",66},{"C",67},{"D",68},{"E",69},{"F",70},{"G",71},
    {"H",72},{"I",73},{"J",74},{"K",75},{"L",76},{"M",77},{"N",78},{"O",79},
    {"P",80},{"Q",81},{"R",82},{"S",83},{"T",84},{"U",85},{"V",86},{"W",87},
    {"X",88},{"Y",89},{"Z",90},{"bracketleft",91},{"backslash",92},
    {"bracketright",93},{"asciicircum",94},{"underscore",95},
    {"grave",96},{"a",97},{"b",98},{"c",99},{"d",100},{"e",101},{"f",102},{"g",103},
    {"h",104},{"i",105},{"j",106},{"k",107},{"l",108},{"m",109},{"n",110},{"o",111},
    {"p",112},{"q",113},{"r",114},{"s",115},{"t",116},{"u",117},{"v",118},{"w",119},
    {"x",120},{"y",121},{"z",122},{"braceleft",123},{"bar",124},
    {"braceright",125},{"asciitilde",126},{},
    {"Euro",0x20ac},{},{"quotesinglbase",0x201a,196},{"florin",0x192,166},
    {"quotedblbase",0x201e,197},{"ellipsis",0x2026,171},{"dagger",0x2020,130},{"daggerdbl",0x2021,194},
    {"circumflex",0x2c6,216},{"perthousand",0x2030,198},{"Scaron",0x160,228},{"guilsinglleft",0x2039,190},
    {"OE",0x152,176},{},{"Zcaron",0x17d,230},{},
    {},{"quoteleft",0x2018,182},{"quoteright",0x2019,183},{"quotedblleft",0x201c,180},
    {"quotedblright",0x201d,181},{"bullet",0x2022,135},{"endash",0x2013,178},{"emdash",0x2014,179},
    {"tilde",0x2dc,217},{"trademark",0x2122,140},{"scaron",0x161,229},{"guilsinglright",0x203a,191},
    {"oe",0x153,177},{},{"zcaron",0x17e,231},{"Ydieresis",0x178,187},
    {},{"exclamdown",161,163},{"cent",162,132},{"sterling",163,133},
    {"currency",164,189},{"yen",165,150},{"brokenbar",166,232},{"section",167,134},
    {"dieresis",168,142},{"copyright",169,139},{"ordfeminine",170,157},{"guillemotleft",171,169},
    {"logicalnot",172,164},{},{"registered",174,138},{"macron",175,218},
    {"degree",176,131},{"plusminus",177,147},{"twosuperior",178,242},{"threesuperior",179,243},
    {"acute",180,141},{"mu",181,151},{"paragraph",182,136},{"periodcentered",183,195},
    {"cedilla",184,222},{"onesuperior",185,241},{"ordmasculine",186,158},{"guillemotright",187,170},
    {"onequarter",188,245},{"onehalf",189,244},{"threequarters",190,246},{"questiondown",191,162},
    {"Agrave",192,173},{"Aacute",193,201},{"Acircumflex",194,199},{"Atilde",195,174},
    {"Adieresis",196,98},{"Aring",197,99},{"AE",198,144},{"Ccedilla",199,100},
    {"Egrave",200,203},{"Eacute",201,101},{"Ecircumflex",202,200},{"Edieresis",203,202},
    {"Igrave",204,207},{"Iacute",205,204},{"Icircumflex",206,205},{"Idieresis",207,206},
    {"Eth",208,233},{"Ntilde",209,102},{"Ograve",210,211},{"Oacute",211,208},
    {"Ocircumflex",212,209},{"Otilde",213,175},{"Odieresis",214,103},{"multiply",215,240},
    {"Oslash",216,145},{"Ugrave",217,214},{"Uacute",218,212},{"Ucircumflex",219,213},
    {"Udieresis",220,104},{"Yacute",221,235},{"Thorn",222,237},{"germandbls",223,137},
    {"agrave",224,106},{"aacute",225,105},{"acircumflex",226,107},{"atilde",227,109},
    {"adieresis",228,108},{"aring",229,110},{"ae",230,160},{"ccedilla",231,111},
    {"egrave",232,113},{"eacute",233,112},{"ecircumflex",234,114},{"edieresis",235,115},
    {"igrave",236,117},{"iacute",237,116},{"icircumflex",238,118},{"idieresis",239,119},
    {"eth",240,234},{"ntilde",241,120},{"ograve",242,122},{"oacute",243,121},
    {"ocircumflex",244,123},{"otilde",245,125},{"odieresis",246,124},{"divide",247,184},
    {"oslash",248,161},{"ugrave",249,127},{"uacute",250,126},{"ucircumflex",251,128},
    {"udieresis",252,129},{"yacute",253,236},{"thorn",254,238},{"ydieresis",255,186},
    // Additional named characters outside WinAnsi.
    {"notequal",0x2260,143},{"infinity",0x221e,146},{"lessequal",0x2264,148},{"greaterequal",0x2265,149},
    {"partialdiff",0x2202,152},{"summation",0x2211,153},{"product",0x220f,154},{"pi",0x03c0,155},
    {"integral",0x222b,156},{"Omega",0x2126,159},{"radical",0x221a,165},{"approxequal",0x2248,167},
    {"Delta",0x2206,168},{"nonbreakingspace",0xa0,172},{"lozenge",0x25ca,185},{"fraction",0x2044,188},
    {"fi",0xfb01,192},{"fl",0xfb02,193},{"apple",0xf8ff,210},{"dotlessi",0x131,215},
    {"breve",0x2d8,219},{"dotaccent",0x2d9,220},{"ring",0x2da,221},{"hungarumlaut",0x2dd,223},
    {"ogonek",0x2db,224},{"caron",0x2c7,225},{"Lslash",0x141,226},{"lslash",0x142,227},
    {"minus",0x2212,239},{"franc",0x20a3,247},{"Gbreve",0x11e,248},{"gbreve",0x11f,249},
    {"Idotaccent",0x130,250},{"Scedilla",0x15e,251},{"scedilla",0x15f,252},
    {"Cacute",0x106,253},{"cacute",0x107,254},{"Ccaron",0x10c,255},{"ccaron",0x10d,256},
    {"dcroat",0x111,257},{"ff",0xfb00},{"ffi",0xfb03},{"ffl",0xfb04},{"nbspace",0xa0}
};

inline constexpr auto standard_post_names = [] {
    std::array<std::string_view,258> result{".notdef",".null","nonmarkingreturn"};
    for (const auto& item : latin_glyphs) {
        if (item.post_index) result[item.post_index]=item.name;
        else if (item.scalar>=32 && item.scalar<=126) result[item.scalar-29u]=item.name;
    }
    return result;
}();
static_assert([] {
    for (auto name : standard_post_names) if (name.empty()) return false;
    for (unsigned i=32u;i<=255u;++i) {
        const auto cp=latin_glyphs[i-32u].scalar;
        if (cp && (i<127u || i>=160u) && i!=cp) return false;
    }
    return true;
}());

} // namespace quantapdf::detail
#endif

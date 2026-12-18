/* HTML helpers for the Markdown parser: tag and attribute scanning,
 * named character references and CSS colours. Pure text functions with
 * no Document state, so they are easy to unit test. */
#include "html.h"

#include <SDL3/SDL.h>

bool html_starts_with_tag(const char *t, size_t n, const char *tag)
{
    const size_t k = SDL_strlen(tag);
    if (n < k + 2 || t[0] != '<' || SDL_strncasecmp(t + 1, tag, k) != 0) return false;
    const char c = t[k + 1];
    return c == '>' || c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '/';
}

/* For text that starts with an HTML tag: the heading level of <h1>...<h6>
 * (else 0), and whether the first tag says align="center" (or is <center>). */
void html_block_info(const char *t, size_t len, uint8_t *level, uint8_t *center)
{
    *level = 0;
    *center = 0;
    if (len > 3 && t[0] == '<' && (t[1] | 32) == 'h' && t[2] >= '1' && t[2] <= '6' &&
        html_starts_with_tag(t, len, (char[]){'h', t[2], 0})) {
        *level = (uint8_t)(t[2] - '0');
    }
    size_t gt = 0;
    while (gt < len && t[gt] != '>') gt++;
    for (size_t p = 0; p + 6 <= gt; ++p) {
        if (SDL_strncasecmp(t + p, "center", 6) == 0) { *center = 1; break; }
    }
}

size_t html_count_tag(const char *t, size_t len, const char *tag)
{
    const size_t k = SDL_strlen(tag);
    size_t n = 0;
    for (size_t i = 0; i + k <= len; ++i) {
        if (t[i] == '<' && SDL_strncasecmp(t + i, tag, k) == 0) n++;
    }
    return n;
}

/* HTML named character references: the HTML 4 set, the common HTML5 ones
 * (&check; &cross; &star; ...) and ASCII punctuation names. Sorted by
 * name (byte order) for the binary search; names are case-sensitive. */
static const struct { const char *name; uint32_t cp; } entities[] = {
    {"AElig", 0xC6}, {"Aacute", 0xC1}, {"Acirc", 0xC2}, {"Agrave", 0xC0}, {"Alpha", 0x391},
    {"Aring", 0xC5}, {"Atilde", 0xC3}, {"Auml", 0xC4}, {"Beta", 0x392}, {"Ccedil", 0xC7},
    {"Chi", 0x3A7}, {"Copf", 0x2102}, {"Dagger", 0x2021}, {"Delta", 0x394}, {"ETH", 0xD0},
    {"Eacute", 0xC9}, {"Ecirc", 0xCA}, {"Egrave", 0xC8}, {"Epsilon", 0x395}, {"Eta", 0x397},
    {"Euml", 0xCB}, {"Gamma", 0x393}, {"Hat", 0x5E}, {"Iacute", 0xCD}, {"Icirc", 0xCE},
    {"Igrave", 0xCC}, {"Iota", 0x399}, {"Iuml", 0xCF}, {"Kappa", 0x39A}, {"Lambda", 0x39B},
    {"Mu", 0x39C}, {"NewLine", 0xA}, {"Nopf", 0x2115}, {"Ntilde", 0xD1}, {"Nu", 0x39D},
    {"Oacute", 0xD3}, {"Ocirc", 0xD4}, {"Ograve", 0xD2}, {"Omega", 0x3A9}, {"Omicron", 0x39F},
    {"Oslash", 0xD8}, {"Otilde", 0xD5}, {"Ouml", 0xD6}, {"Phi", 0x3A6}, {"Pi", 0x3A0},
    {"Prime", 0x2033}, {"Psi", 0x3A8}, {"Qopf", 0x211A}, {"Rho", 0x3A1}, {"Ropf", 0x211D},
    {"Sigma", 0x3A3}, {"THORN", 0xDE}, {"Tau", 0x3A4}, {"Theta", 0x398}, {"Uacute", 0xDA},
    {"Ucirc", 0xDB}, {"Ugrave", 0xD9}, {"Upsilon", 0x3A5}, {"Uuml", 0xDC}, {"Xi", 0x39E},
    {"Yacute", 0xDD}, {"Zeta", 0x396}, {"Zopf", 0x2124}, {"aacute", 0xE1}, {"acirc", 0xE2},
    {"acute", 0xB4}, {"aelig", 0xE6}, {"agrave", 0xE0}, {"alpha", 0x3B1}, {"amp", 0x26},
    {"and", 0x2227}, {"ang", 0x2220}, {"angst", 0xC5}, {"apos", 0x27}, {"approx", 0x2248},
    {"aring", 0xE5}, {"ast", 0x2A}, {"asymp", 0x2248}, {"atilde", 0xE3}, {"auml", 0xE4},
    {"bdquo", 0x201E}, {"beta", 0x3B2}, {"bigstar", 0x2605}, {"blacksquare", 0x25AA},
    {"brvbar", 0xA6}, {"bsol", 0x5C}, {"bull", 0x2022}, {"cap", 0x2229}, {"ccedil", 0xE7},
    {"cedil", 0xB8}, {"cent", 0xA2}, {"centerdot", 0xB7}, {"check", 0x2713}, {"checkmark", 0x2713},
    {"chi", 0x3C7}, {"cir", 0x25CB}, {"circ", 0x2C6}, {"clubs", 0x2663}, {"colon", 0x3A},
    {"comma", 0x2C}, {"commat", 0x40}, {"compfn", 0x2218}, {"cong", 0x2245}, {"copy", 0xA9},
    {"crarr", 0x21B5}, {"cross", 0x2717}, {"cup", 0x222A}, {"curren", 0xA4}, {"dArr", 0x21D3},
    {"dagger", 0x2020}, {"darr", 0x2193}, {"dash", 0x2010}, {"deg", 0xB0}, {"delta", 0x3B4},
    {"diams", 0x2666}, {"div", 0xF7}, {"divide", 0xF7}, {"dollar", 0x24}, {"downarrow", 0x2193},
    {"eacute", 0xE9}, {"ecirc", 0xEA}, {"egrave", 0xE8}, {"empty", 0x2205}, {"emsp", 0x2003},
    {"emsp13", 0x2004}, {"emsp14", 0x2005}, {"ensp", 0x2002}, {"epsilon", 0x3B5}, {"equals", 0x3D},
    {"equiv", 0x2261}, {"eta", 0x3B7}, {"eth", 0xF0}, {"euml", 0xEB}, {"euro", 0x20AC},
    {"excl", 0x21}, {"exist", 0x2203}, {"female", 0x2640}, {"flat", 0x266D}, {"forall", 0x2200},
    {"frac12", 0xBD}, {"frac14", 0xBC}, {"frac34", 0xBE}, {"frasl", 0x2044}, {"frown", 0x2322},
    {"gamma", 0x3B3}, {"ge", 0x2265}, {"geq", 0x2265}, {"grave", 0x60}, {"gt", 0x3E},
    {"hArr", 0x21D4}, {"hairsp", 0x200A}, {"harr", 0x2194}, {"hearts", 0x2665}, {"hellip", 0x2026},
    {"horbar", 0x2015}, {"hyphen", 0x2010}, {"iacute", 0xED}, {"icirc", 0xEE}, {"iexcl", 0xA1},
    {"igrave", 0xEC}, {"infin", 0x221E}, {"int", 0x222B}, {"iota", 0x3B9},
    {"iquest", 0xBF}, {"isin", 0x2208}, {"iuml", 0xEF}, {"kappa", 0x3BA}, {"lArr", 0x21D0},
    {"lambda", 0x3BB}, {"lang", 0x27E8}, {"laquo", 0xAB}, {"larr", 0x2190}, {"lbrace", 0x7B},
    {"lbrack", 0x5B}, {"lceil", 0x2308}, {"lcub", 0x7B}, {"ldquo", 0x201C}, {"ldquor", 0x201E},
    {"le", 0x2264}, {"leftarrow", 0x2190}, {"leftrightarrow", 0x2194}, {"leq", 0x2264},
    {"lfloor", 0x230A}, {"lowast", 0x2217}, {"lowbar", 0x5F}, {"loz", 0x25CA}, {"lpar", 0x28},
    {"lrm", 0x200E}, {"lsaquo", 0x2039}, {"lsqb", 0x5B}, {"lsquo", 0x2018}, {"lsquor", 0x201A},
    {"lt", 0x3C}, {"macr", 0xAF}, {"male", 0x2642}, {"marker", 0x25AE}, {"mdash", 0x2014},
    {"micro", 0xB5}, {"mid", 0x2223}, {"middot", 0xB7}, {"minus", 0x2212}, {"mnplus", 0x2213},
    {"mu", 0x3BC}, {"nabla", 0x2207}, {"natural", 0x266E}, {"nbsp", 0xA0}, {"ndash", 0x2013},
    {"ne", 0x2260}, {"neq", 0x2260}, {"nexist", 0x2204}, {"ni", 0x220B}, {"nmid", 0x2224},
    {"not", 0xAC}, {"notin", 0x2209}, {"nsub", 0x2284}, {"ntilde", 0xF1}, {"nu", 0x3BD},
    {"num", 0x23}, {"numsp", 0x2007}, {"oacute", 0xF3}, {"ocirc", 0xF4}, {"ograve", 0xF2},
    {"ohm", 0x2126}, {"oline", 0x203E}, {"omega", 0x3C9}, {"omicron", 0x3BF}, {"oplus", 0x2295},
    {"or", 0x2228}, {"ordf", 0xAA}, {"ordm", 0xBA}, {"oslash", 0xF8}, {"otilde", 0xF5},
    {"otimes", 0x2297}, {"ouml", 0xF6}, {"para", 0xB6}, {"parallel", 0x2225}, {"part", 0x2202},
    {"percnt", 0x25}, {"period", 0x2E}, {"permil", 0x2030}, {"perp", 0x22A5}, {"phi", 0x3C6},
    {"phone", 0x260E}, {"pi", 0x3C0}, {"piv", 0x3D6}, {"plus", 0x2B}, {"plusmn", 0xB1},
    {"pm", 0xB1}, {"pound", 0xA3}, {"prime", 0x2032}, {"prod", 0x220F}, {"prop", 0x221D},
    {"psi", 0x3C8}, {"puncsp", 0x2008}, {"quest", 0x3F}, {"quot", 0x22}, {"rArr", 0x21D2},
    {"radic", 0x221A}, {"rang", 0x27E9}, {"raquo", 0xBB}, {"rarr", 0x2192}, {"rbrace", 0x7D},
    {"rbrack", 0x5D}, {"rceil", 0x2309}, {"rcub", 0x7D}, {"rdquo", 0x201D}, {"rdquor", 0x201D},
    {"rect", 0x25AD}, {"reg", 0xAE}, {"rfloor", 0x230B}, {"rho", 0x3C1}, {"rightarrow", 0x2192},
    {"rlm", 0x200F}, {"rpar", 0x29}, {"rsaquo", 0x203A}, {"rsqb", 0x5D}, {"rsquo", 0x2019},
    {"rsquor", 0x2019}, {"sbquo", 0x201A}, {"sdot", 0x22C5}, {"sect", 0xA7}, {"semi", 0x3B},
    {"setminus", 0x2216}, {"sharp", 0x266F}, {"shy", 0xAD}, {"sigma", 0x3C3}, {"sigmaf", 0x3C2},
    {"sim", 0x223C}, {"smile", 0x2323}, {"sol", 0x2F}, {"spades", 0x2660}, {"squ", 0x25A1},
    {"square", 0x25A1}, {"squf", 0x25AA}, {"star", 0x2606}, {"starf", 0x2605}, {"sub", 0x2282},
    {"sube", 0x2286}, {"sum", 0x2211}, {"sung", 0x266A}, {"sup", 0x2283}, {"sup1", 0xB9},
    {"sup2", 0xB2}, {"sup3", 0xB3}, {"supe", 0x2287}, {"szlig", 0xDF}, {"tab", 0x9}, {"tau", 0x3C4},
    {"there4", 0x2234}, {"theta", 0x3B8}, {"thetasym", 0x3D1}, {"thinsp", 0x2009}, {"thorn", 0xFE},
    {"tilde", 0x2DC}, {"times", 0xD7}, {"trade", 0x2122}, {"trie", 0x225C}, {"uArr", 0x21D1},
    {"uacute", 0xFA}, {"uarr", 0x2191}, {"ucirc", 0xFB}, {"ugrave", 0xF9}, {"uml", 0xA8},
    {"uparrow", 0x2191}, {"upsih", 0x3D2}, {"upsilon", 0x3C5}, {"uuml", 0xFC},
    {"varnothing", 0x2205}, {"verbar", 0x7C}, {"vert", 0x7C}, {"xi", 0x3BE}, {"yacute", 0xFD},
    {"yen", 0xA5}, {"yuml", 0xFF}, {"zeta", 0x3B6}, {"zwj", 0x200D}, {"zwnj", 0x200C},
};

/* Code point of the entity name[0, n), 0 if unknown. */
uint32_t html_entity(const char *name, size_t n)
{
    size_t lo = 0, hi = SDL_arraysize(entities);
    while (lo < hi) {
        const size_t mid = (lo + hi) / 2;
        const char *e = entities[mid].name;
        int c = SDL_strncmp(e, name, n);
        if (c == 0 && e[n] != 0) c = 1;
        if (c == 0) return entities[mid].cp;
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return 0;
}

/* The value of attribute `name` in the HTML tag t[s, e): true and its range
 * [*vs, *ve) when present. */
bool html_attr(const char *t, uint32_t s, uint32_t e, const char *name, uint32_t *vs, uint32_t *ve)
{
    const size_t nl = SDL_strlen(name);
    for (uint32_t k = s + 2; k + nl < e; ++k) {
        if (!SDL_isspace((unsigned char)t[k - 1]) || SDL_strncasecmp(t + k, name, nl) != 0) continue;
        uint32_t q = k + (uint32_t)nl;
        while (q < e && SDL_isspace((unsigned char)t[q])) q++;
        if (q >= e || t[q] != '=') continue;
        q++;
        while (q < e && SDL_isspace((unsigned char)t[q])) q++;
        if (q < e && (t[q] == '"' || t[q] == '\'')) {
            char quote = t[q];
            *vs = ++q;
            while (q < e && t[q] != quote) q++;
        } else {
            *vs = q;
            while (q < e && !SDL_isspace((unsigned char)t[q]) && t[q] != '>' && t[q] != '/') q++;
        }
        *ve = q;
        return true;
    }
    return false;
}

/* The lower-case name of the HTML tag t[s, e) ("br", "kbd"), and whether it
 * is a closing tag. Empty for comments, <!DOCTYPE> and the like. */
void html_tag_name(const char *t, uint32_t s, uint32_t e, char name[12], bool *closing)
{
    uint32_t k = s + 1;
    *closing = k < e && t[k] == '/';
    if (*closing) k++;
    size_t n = 0;
    while (k < e && n < 11 && (SDL_isalnum((unsigned char)t[k]))) {
        name[n++] = (char)SDL_tolower((unsigned char)t[k]);
        k++;
    }
    name[n] = 0;
}

uint16_t html_number(const char *t, uint32_t s, uint32_t e, const char *attr)
{
    uint32_t vs, ve;
    if (!html_attr(t, s, e, attr, &vs, &ve) || ve <= vs) return 0;
    uint32_t v = 0;
    for (uint32_t k = vs; k < ve; ++k) {
        if (t[k] < '0' || t[k] > '9') return 0; /* "50%", "auto": not pixels */
        v = v * 10 + (uint32_t)(t[k] - '0');
        if (v > 8192) return 0;
    }
    return (uint16_t)v;
}

/* "red", "#f00", "#ff0000", "rgb(255, 0, 0)": RGBA, 0 if not understood. */
uint32_t html_css_color(const char *v, size_t n)
{
    while (n && SDL_isspace((unsigned char)*v)) { v++; n--; }
    while (n && (SDL_isspace((unsigned char)v[n - 1]) || v[n - 1] == ';')) n--;
    if (n == 0) return 0;
    if (v[0] == '#') {
        uint32_t x = 0;
        for (size_t i = 1; i < n; ++i) {
            const char c = v[i];
            const int d = c >= '0' && c <= '9' ? c - '0' : (c | 32) >= 'a' && (c | 32) <= 'f' ? (c | 32) - 'a' + 10 : -1;
            if (d < 0) return 0;
            x = x * 16 + (uint32_t)d;
        }
        if (n == 4) return ((x >> 8 & 15) * 0x11u) << 24 | ((x >> 4 & 15) * 0x11u) << 16 | ((x & 15) * 0x11u) << 8 | 0xFF;
        if (n == 7) return x << 8 | 0xFF;
        return 0;
    }
    if (n > 4 && SDL_strncasecmp(v, "rgb", 3) == 0) {
        uint32_t c[3] = {0}, k = 0;
        size_t i = 3;
        while (i < n && v[i] != '(') i++;
        for (; i < n && k < 3; ++i) {
            if (!SDL_isdigit((unsigned char)v[i])) continue;
            uint32_t x = 0;
            while (i < n && SDL_isdigit((unsigned char)v[i])) x = x * 10 + (uint32_t)(v[i++] - '0');
            c[k++] = SDL_min(x, 255u);
        }
        return k == 3 ? c[0] << 24 | c[1] << 16 | c[2] << 8 | 0xFF : 0;
    }
    static const struct { const char *name; uint32_t rgb; } named[] = {
        {"black", 0x000000}, {"white", 0xFFFFFF}, {"red", 0xFF0000}, {"green", 0x008000}, {"blue", 0x0000FF},
        {"yellow", 0xFFFF00}, {"orange", 0xFFA500}, {"purple", 0x800080}, {"gray", 0x808080}, {"grey", 0x808080},
        {"silver", 0xC0C0C0}, {"maroon", 0x800000}, {"olive", 0x808000}, {"lime", 0x00FF00}, {"aqua", 0x00FFFF},
        {"cyan", 0x00FFFF}, {"teal", 0x008080}, {"navy", 0x000080}, {"fuchsia", 0xFF00FF}, {"magenta", 0xFF00FF},
        {"pink", 0xFFC0CB}, {"brown", 0xA52A2A}, {"gold", 0xFFD700}, {"darkred", 0x8B0000}, {"darkgreen", 0x006400},
        {"darkblue", 0x00008B}, {"darkorange", 0xFF8C00}, {"crimson", 0xDC143C}, {"orangered", 0xFF4500},
        {"tomato", 0xFF6347}, {"limegreen", 0x32CD32}, {"forestgreen", 0x228B22}, {"seagreen", 0x2E8B57},
        {"royalblue", 0x4169E1}, {"steelblue", 0x4682B4}, {"dodgerblue", 0x1E90FF}, {"violet", 0xEE82EE},
        {"indigo", 0x4B0082}, {"darkgray", 0xA9A9A9}, {"darkgrey", 0xA9A9A9}, {"lightgray", 0xD3D3D3},
        {"lightgrey", 0xD3D3D3}, {"goldenrod", 0xDAA520}, {"chocolate", 0xD2691E}, {"salmon", 0xFA8072},
    };
    for (size_t i = 0; i < SDL_arraysize(named); ++i) {
        if (SDL_strlen(named[i].name) == n && SDL_strncasecmp(v, named[i].name, n) == 0) return named[i].rgb << 8 | 0xFF;
    }
    return 0;
}

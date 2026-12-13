/*
 * LaTeX math typeset with an OpenType MATH table (see math.h).
 *
 * Three stages:
 *   parse   LaTeX -> a tree of TeX atoms (Node): characters with a class
 *           (Ord, Op, Bin, Rel, Open, Close, Punct, Inner), groups,
 *           fractions, radicals, accents, \left..\right, arrays, scripts.
 *   layout  atoms -> boxes (width, height, depth) by the rules of the
 *           TeXbook's Appendix G, with every size and gap from the font's
 *           MATH constants (as MathML Core does it); the result is a flat
 *           list of glyphs (by index) and filled rectangles.
 *   draw    the list, at a position, with mdv's text engine.
 */
#include "texmath.h"
#include "assets.h"
#include "text.h"

#include <hb.h>
#include <hb-ot.h>

/* ----------------------------------------------------------- symbols -- */

enum { K_ORD, K_OP, K_REL, K_BIG, K_FUNC, K_OPEN, K_CLOSE, K_PUNCT };

typedef struct Sym { const char *name; const char *text; uint8_t kind; } Sym;

/* Sorted by name (byte order) for the binary search. K_OP is a binary
 * operator, K_BIG a large operator, K_FUNC an upright function name. */
static const Sym SYMS[] = {
    {"Alpha", "\xCE\x91", K_ORD}, {"Beta", "\xCE\x92", K_ORD}, {"Box", "\xE2\x96\xA1", K_ORD},
    {"Chi", "\xCE\xA7", K_ORD}, {"Delta", "\xCE\x94", K_ORD}, {"Downarrow", "\xE2\x87\x93", K_REL},
    {"Epsilon", "\xCE\x95", K_ORD}, {"Eta", "\xCE\x97", K_ORD}, {"Gamma", "\xCE\x93", K_ORD},
    {"Im", "\xE2\x84\x91", K_ORD}, {"Iota", "\xCE\x99", K_ORD}, {"Kappa", "\xCE\x9A", K_ORD},
    {"Lambda", "\xCE\x9B", K_ORD}, {"Leftarrow", "\xE2\x87\x90", K_REL},
    {"Leftrightarrow", "\xE2\x87\x94", K_REL}, {"Longleftarrow", "\xE2\x9F\xB8", K_REL},
    {"Longleftrightarrow", "\xE2\x9F\xBA", K_REL}, {"Longrightarrow", "\xE2\x9F\xB9", K_REL},
    {"Mu", "\xCE\x9C", K_ORD}, {"Nu", "\xCE\x9D", K_ORD}, {"Omega", "\xCE\xA9", K_ORD},
    {"Omicron", "\xCE\x9F", K_ORD}, {"P", "\xC2\xB6", K_ORD}, {"Phi", "\xCE\xA6", K_ORD},
    {"Pi", "\xCE\xA0", K_ORD}, {"Pr", "Pr", K_FUNC}, {"Psi", "\xCE\xA8", K_ORD},
    {"Re", "\xE2\x84\x9C", K_ORD}, {"Rho", "\xCE\xA1", K_ORD}, {"Rightarrow", "\xE2\x87\x92", K_REL},
    {"S", "\xC2\xA7", K_ORD}, {"Sigma", "\xCE\xA3", K_ORD}, {"Tau", "\xCE\xA4", K_ORD},
    {"Theta", "\xCE\x98", K_ORD}, {"Uparrow", "\xE2\x87\x91", K_REL}, {"Updownarrow", "\xE2\x87\x95", K_REL},
    {"Upsilon", "\xCE\xA5", K_ORD}, {"Vert", "\xE2\x80\x96", K_ORD}, {"Xi", "\xCE\x9E", K_ORD},
    {"Zeta", "\xCE\x96", K_ORD}, {"aleph", "\xE2\x84\xB5", K_ORD}, {"alpha", "\xCE\xB1", K_ORD},
    {"amalg", "\xE2\xA8\xBF", K_OP}, {"angle", "\xE2\x88\xA0", K_ORD}, {"approx", "\xE2\x89\x88", K_REL},
    {"arccos", "arccos", K_FUNC}, {"arccot", "arccot", K_FUNC}, {"arcsin", "arcsin", K_FUNC},
    {"arctan", "arctan", K_FUNC}, {"arg", "arg", K_FUNC}, {"argmax", "arg max", K_FUNC},
    {"argmin", "arg min", K_FUNC}, {"ast", "\xE2\x88\x97", K_OP}, {"asymp", "\xE2\x89\x8D", K_REL},
    {"beta", "\xCE\xB2", K_ORD}, {"beth", "\xE2\x84\xB6", K_ORD}, {"bigcap", "\xE2\x8B\x82", K_BIG},
    {"bigcup", "\xE2\x8B\x83", K_BIG}, {"bigodot", "\xE2\xA8\x80", K_BIG},
    {"bigoplus", "\xE2\xA8\x81", K_BIG}, {"bigotimes", "\xE2\xA8\x82", K_BIG},
    {"bigsqcup", "\xE2\xA8\x86", K_BIG}, {"bigtriangledown", "\xE2\x96\xBD", K_OP},
    {"bigtriangleup", "\xE2\x96\xB3", K_OP}, {"biguplus", "\xE2\xA8\x84", K_BIG},
    {"bigvee", "\xE2\x8B\x81", K_BIG}, {"bigwedge", "\xE2\x8B\x80", K_BIG},
    {"blacksquare", "\xE2\x96\xA0", K_ORD}, {"bot", "\xE2\x8A\xA5", K_ORD}, {"bowtie", "\xE2\x8B\x88", K_REL},
    {"boxminus", "\xE2\x8A\x9F", K_OP}, {"boxplus", "\xE2\x8A\x9E", K_OP}, {"boxtimes", "\xE2\x8A\xA0", K_OP},
    {"bullet", "\xE2\x88\x99", K_OP}, {"cap", "\xE2\x88\xA9", K_OP}, {"cdot", "\xC2\xB7", K_OP},
    {"cdotp", "\xC2\xB7", K_PUNCT}, {"cdots", "\xE2\x8B\xAF", K_ORD}, {"checkmark", "\xE2\x9C\x93", K_ORD},
    {"chi", "\xCF\x87", K_ORD}, {"circ", "\xE2\x88\x98", K_OP}, {"clubsuit", "\xE2\x99\xA3", K_ORD},
    {"colon", "\x3A", K_PUNCT}, {"complement", "\xE2\x88\x81", K_ORD}, {"cong", "\xE2\x89\x85", K_REL},
    {"coprod", "\xE2\x88\x90", K_BIG}, {"cos", "cos", K_FUNC}, {"cosh", "cosh", K_FUNC},
    {"cot", "cot", K_FUNC}, {"coth", "coth", K_FUNC}, {"csc", "csc", K_FUNC}, {"csch", "csch", K_FUNC},
    {"ctg", "ctg", K_FUNC}, {"cup", "\xE2\x88\xAA", K_OP}, {"dag", "\xE2\x80\xA0", K_ORD},
    {"dagger", "\xE2\x80\xA0", K_OP}, {"dashv", "\xE2\x8A\xA3", K_REL}, {"ddag", "\xE2\x80\xA1", K_ORD},
    {"ddagger", "\xE2\x80\xA1", K_OP}, {"ddots", "\xE2\x8B\xB1", K_ORD}, {"deg", "deg", K_FUNC},
    {"degree", "\xC2\xB0", K_ORD}, {"delta", "\xCE\xB4", K_ORD}, {"det", "det", K_FUNC},
    {"diamond", "\xE2\x8B\x84", K_OP}, {"diamondsuit", "\xE2\x99\xA2", K_ORD}, {"digamma", "\xCF\x9D", K_ORD},
    {"dim", "dim", K_FUNC}, {"div", "\xC3\xB7", K_OP}, {"doteq", "\xE2\x89\x90", K_REL},
    {"dots", "\xE2\x80\xA6", K_ORD}, {"dotsb", "\xE2\x8B\xAF", K_ORD}, {"dotsc", "\xE2\x80\xA6", K_ORD},
    {"dotsi", "\xE2\x8B\xAF", K_ORD}, {"dotsm", "\xE2\x8B\xAF", K_ORD}, {"dotso", "\xE2\x80\xA6", K_ORD},
    {"downarrow", "\xE2\x86\x93", K_REL}, {"ell", "\xE2\x84\x93", K_ORD}, {"emptyset", "\xE2\x88\x85", K_ORD},
    {"epsilon", "\xCF\xB5", K_ORD}, {"equiv", "\xE2\x89\xA1", K_REL}, {"eta", "\xCE\xB7", K_ORD},
    {"eth", "\xC3\xB0", K_ORD}, {"exists", "\xE2\x88\x83", K_ORD}, {"exp", "exp", K_FUNC},
    {"flat", "\xE2\x99\xAD", K_ORD}, {"forall", "\xE2\x88\x80", K_ORD}, {"gamma", "\xCE\xB3", K_ORD},
    {"gcd", "gcd", K_FUNC}, {"ge", "\xE2\x89\xA5", K_REL}, {"geq", "\xE2\x89\xA5", K_REL},
    {"geqq", "\xE2\x89\xA7", K_REL}, {"geqslant", "\xE2\xA9\xBE", K_REL}, {"gets", "\xE2\x86\x90", K_REL},
    {"gg", "\xE2\x89\xAB", K_REL}, {"gimel", "\xE2\x84\xB7", K_ORD}, {"gt", "\x3E", K_REL},
    {"gtrsim", "\xE2\x89\xB3", K_REL}, {"hbar", "\xE2\x84\x8F", K_ORD}, {"heartsuit", "\xE2\x99\xA1", K_ORD},
    {"hom", "hom", K_FUNC}, {"hookleftarrow", "\xE2\x86\xA9", K_REL},
    {"hookrightarrow", "\xE2\x86\xAA", K_REL}, {"hslash", "\xE2\x84\x8F", K_ORD},
    {"iff", "\xE2\x9F\xBA", K_REL}, {"iiiint", "\xE2\xA8\x8C", K_BIG}, {"iiint", "\xE2\x88\xAD", K_BIG},
    {"iint", "\xE2\x88\xAC", K_BIG}, {"imath", "\xF0\x9D\x9A\xA4", K_ORD},
    {"impliedby", "\xE2\x9F\xB8", K_REL}, {"implies", "\xE2\x9F\xB9", K_REL}, {"in", "\xE2\x88\x88", K_REL},
    {"inf", "inf", K_FUNC}, {"infty", "\xE2\x88\x9E", K_ORD}, {"injlim", "inj lim", K_FUNC},
    {"int", "\xE2\x88\xAB", K_BIG}, {"intercal", "\xE2\x8A\xBA", K_OP}, {"iota", "\xCE\xB9", K_ORD},
    {"jmath", "\xF0\x9D\x9A\xA5", K_ORD}, {"kappa", "\xCE\xBA", K_ORD}, {"ker", "ker", K_FUNC},
    {"lVert", "\xE2\x80\x96", K_OPEN}, {"lambda", "\xCE\xBB", K_ORD}, {"land", "\xE2\x88\xA7", K_OP},
    {"langle", "\xE2\x9F\xA8", K_OPEN}, {"lbrace", "{", K_OPEN}, {"lbrack", "\x5B", K_OPEN},
    {"lceil", "\xE2\x8C\x88", K_OPEN}, {"ldotp", "\x2E", K_PUNCT}, {"ldots", "\xE2\x80\xA6", K_ORD},
    {"le", "\xE2\x89\xA4", K_REL}, {"leadsto", "\xE2\x87\x9D", K_REL}, {"leftarrow", "\xE2\x86\x90", K_REL},
    {"leftharpoonup", "\xE2\x86\xBC", K_REL}, {"leftrightarrow", "\xE2\x86\x94", K_REL},
    {"leq", "\xE2\x89\xA4", K_REL}, {"leqq", "\xE2\x89\xA6", K_REL}, {"leqslant", "\xE2\xA9\xBD", K_REL},
    {"lesssim", "\xE2\x89\xB2", K_REL}, {"lfloor", "\xE2\x8C\x8A", K_OPEN}, {"lg", "lg", K_FUNC},
    {"lhd", "\xE2\x8A\xB2", K_OP}, {"lim", "lim", K_FUNC}, {"liminf", "lim inf", K_FUNC},
    {"limsup", "lim sup", K_FUNC}, {"ll", "\xE2\x89\xAA", K_REL}, {"ln", "ln", K_FUNC},
    {"lnot", "\xC2\xAC", K_ORD}, {"log", "log", K_FUNC}, {"longleftarrow", "\xE2\x9F\xB5", K_REL},
    {"longleftrightarrow", "\xE2\x9F\xB7", K_REL}, {"longmapsto", "\xE2\x9F\xBC", K_REL},
    {"longrightarrow", "\xE2\x9F\xB6", K_REL}, {"lor", "\xE2\x88\xA8", K_OP},
    {"lozenge", "\xE2\x97\x8A", K_ORD}, {"lt", "\x3C", K_REL}, {"lvert", "\x7C", K_OPEN},
    {"mapsto", "\xE2\x86\xA6", K_REL}, {"max", "max", K_FUNC}, {"measuredangle", "\xE2\x88\xA1", K_ORD},
    {"mho", "\xE2\x84\xA7", K_ORD}, {"mid", "\xE2\x88\xA3", K_REL}, {"min", "min", K_FUNC},
    {"mod", "mod", K_FUNC}, {"models", "\xE2\x8A\xA7", K_REL}, {"mp", "\xE2\x88\x93", K_OP},
    {"mu", "\xCE\xBC", K_ORD}, {"nabla", "\xE2\x88\x87", K_ORD}, {"natural", "\xE2\x99\xAE", K_ORD},
    {"ncong", "\xE2\x89\x87", K_REL}, {"ne", "\xE2\x89\xA0", K_REL}, {"nearrow", "\xE2\x86\x97", K_REL},
    {"neg", "\xC2\xAC", K_ORD}, {"neq", "\xE2\x89\xA0", K_REL}, {"nexists", "\xE2\x88\x84", K_ORD},
    {"ngeq", "\xE2\x89\xB1", K_REL}, {"ni", "\xE2\x88\x8B", K_REL}, {"nleq", "\xE2\x89\xB0", K_REL},
    {"nmid", "\xE2\x88\xA4", K_REL}, {"notin", "\xE2\x88\x89", K_REL}, {"nparallel", "\xE2\x88\xA6", K_REL},
    {"nsubseteq", "\xE2\x8A\x88", K_REL}, {"nsupseteq", "\xE2\x8A\x89", K_REL}, {"nu", "\xCE\xBD", K_ORD},
    {"nwarrow", "\xE2\x86\x96", K_REL}, {"odot", "\xE2\x8A\x99", K_OP}, {"oiiint", "\xE2\x88\xB0", K_BIG},
    {"oiint", "\xE2\x88\xAF", K_BIG}, {"oint", "\xE2\x88\xAE", K_BIG}, {"omega", "\xCF\x89", K_ORD},
    {"omicron", "\xCE\xBF", K_ORD}, {"ominus", "\xE2\x8A\x96", K_OP}, {"oplus", "\xE2\x8A\x95", K_OP},
    {"oslash", "\xE2\x8A\x98", K_OP}, {"otimes", "\xE2\x8A\x97", K_OP}, {"owns", "\xE2\x88\x8B", K_REL},
    {"parallel", "\xE2\x88\xA5", K_REL}, {"partial", "\xE2\x88\x82", K_ORD}, {"perp", "\xE2\x8A\xA5", K_REL},
    {"phi", "\xCF\x95", K_ORD}, {"pi", "\xCF\x80", K_ORD}, {"pm", "\xC2\xB1", K_OP},
    {"prec", "\xE2\x89\xBA", K_REL}, {"preceq", "\xE2\xAA\xAF", K_REL}, {"prime", "\xE2\x80\xB2", K_ORD},
    {"prod", "\xE2\x88\x8F", K_BIG}, {"projlim", "proj lim", K_FUNC}, {"propto", "\xE2\x88\x9D", K_REL},
    {"psi", "\xCF\x88", K_ORD}, {"qed", "\xE2\x88\x8E", K_ORD}, {"rVert", "\xE2\x80\x96", K_CLOSE},
    {"rangle", "\xE2\x9F\xA9", K_CLOSE}, {"rbrace", "}", K_CLOSE}, {"rbrack", "\x5D", K_CLOSE},
    {"rceil", "\xE2\x8C\x89", K_CLOSE}, {"rfloor", "\xE2\x8C\x8B", K_CLOSE}, {"rhd", "\xE2\x8A\xB3", K_OP},
    {"rho", "\xCF\x81", K_ORD}, {"rightarrow", "\xE2\x86\x92", K_REL},
    {"rightharpoonup", "\xE2\x87\x80", K_REL}, {"rightleftharpoons", "\xE2\x87\x8C", K_REL},
    {"rvert", "\x7C", K_CLOSE}, {"searrow", "\xE2\x86\x98", K_REL}, {"sec", "sec", K_FUNC},
    {"sech", "sech", K_FUNC}, {"setminus", "\xE2\x88\x96", K_OP}, {"sgn", "sgn", K_FUNC},
    {"sharp", "\xE2\x99\xAF", K_ORD}, {"sigma", "\xCF\x83", K_ORD}, {"sim", "\xE2\x88\xBC", K_REL},
    {"simeq", "\xE2\x89\x83", K_REL}, {"sin", "sin", K_FUNC}, {"sinh", "sinh", K_FUNC},
    {"smallsetminus", "\xE2\x88\x96", K_OP}, {"spadesuit", "\xE2\x99\xA0", K_ORD},
    {"sqcap", "\xE2\x8A\x93", K_OP}, {"sqcup", "\xE2\x8A\x94", K_OP}, {"sqsubseteq", "\xE2\x8A\x91", K_REL},
    {"sqsupseteq", "\xE2\x8A\x92", K_REL}, {"square", "\xE2\x96\xA1", K_ORD}, {"star", "\xE2\x8B\x86", K_OP},
    {"subset", "\xE2\x8A\x82", K_REL}, {"subseteq", "\xE2\x8A\x86", K_REL},
    {"subsetneq", "\xE2\x8A\x8A", K_REL}, {"succ", "\xE2\x89\xBB", K_REL}, {"succeq", "\xE2\xAA\xB0", K_REL},
    {"sum", "\xE2\x88\x91", K_BIG}, {"sup", "sup", K_FUNC}, {"supset", "\xE2\x8A\x83", K_REL},
    {"supseteq", "\xE2\x8A\x87", K_REL}, {"supsetneq", "\xE2\x8A\x8B", K_REL},
    {"surd", "\xE2\x88\x9A", K_ORD}, {"swarrow", "\xE2\x86\x99", K_REL}, {"tan", "tan", K_FUNC},
    {"tanh", "tanh", K_FUNC}, {"tau", "\xCF\x84", K_ORD}, {"tg", "tg", K_FUNC},
    {"therefore", "\xE2\x88\xB4", K_REL}, {"theta", "\xCE\xB8", K_ORD}, {"times", "\xC3\x97", K_OP},
    {"to", "\xE2\x86\x92", K_REL}, {"top", "\xE2\x8A\xA4", K_ORD}, {"triangle", "\xE2\x96\xB3", K_ORD},
    {"triangleleft", "\xE2\x97\x81", K_OP}, {"triangleq", "\xE2\x89\x9C", K_REL},
    {"triangleright", "\xE2\x96\xB7", K_OP}, {"uparrow", "\xE2\x86\x91", K_REL},
    {"updownarrow", "\xE2\x86\x95", K_REL}, {"uplus", "\xE2\x8A\x8E", K_OP}, {"upsilon", "\xCF\x85", K_ORD},
    {"varTheta", "\xCF\xB4", K_ORD}, {"varepsilon", "\xCE\xB5", K_ORD}, {"varkappa", "\xCF\xB0", K_ORD},
    {"varnothing", "\xE2\x88\x85", K_ORD}, {"varphi", "\xCF\x86", K_ORD}, {"varpi", "\xCF\x96", K_ORD},
    {"varrho", "\xCF\xB1", K_ORD}, {"varsigma", "\xCF\x82", K_ORD}, {"vartheta", "\xCF\x91", K_ORD},
    {"vdash", "\xE2\x8A\xA2", K_REL}, {"vdots", "\xE2\x8B\xAE", K_ORD}, {"vee", "\xE2\x88\xA8", K_OP},
    {"vert", "\x7C", K_ORD}, {"wedge", "\xE2\x88\xA7", K_OP}, {"wp", "\xE2\x84\x98", K_ORD},
    {"xi", "\xCE\xBE", K_ORD}, {"zeta", "\xCE\xB6", K_ORD},
};

static const Sym *find_sym(const char *name, size_t n)
{
    size_t lo = 0, hi = SDL_arraysize(SYMS);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        const char *e = SYMS[mid].name;
        int c = SDL_strncmp(e, name, n);
        if (c == 0 && e[n] != 0) c = 1;
        if (c == 0) return &SYMS[mid];
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    return NULL;
}

static uint32_t utf8_next(const char *s, size_t n, size_t *i)
{
    const unsigned char c = (unsigned char)s[*i];
    uint32_t cp = c;
    size_t len = 1;
    if (c >= 0xF0) { cp = c & 0x07; len = 4; }
    else if (c >= 0xE0) { cp = c & 0x0F; len = 3; }
    else if (c >= 0xC0) { cp = c & 0x1F; len = 2; }
    if (*i + len > n) len = 1, cp = c;
    for (size_t k = 1; k < len; ++k) cp = (cp << 6) | ((unsigned char)s[*i + k] & 0x3F);
    *i += len;
    return cp;
}

/* ------------------------------------------------------------- atoms -- */

enum { C_ORD, C_OP, C_BIN, C_REL, C_OPEN, C_CLOSE, C_PUNCT, C_INNER, C_NONE };

typedef enum NodeKind {
    NK_CHAR,      /* one character: cp (cp2 = the plain letter, if cp is a math alphabet one) */
    NK_RUN,       /* upright word (function names): str */
    NK_TEXT,      /* \text{..}: str, spaces kept */
    NK_GROUP,     /* {..}, \mathrm{..}, \operatorname{..}: body */
    NK_FRAC,      /* body over body2; amount = rule (1 = the font's, 0 = none); cp / cp2 delimiters */
    NK_SQRT,      /* body, index body2 */
    NK_ACCENT,    /* accent cp over body (NF_WIDE: stretched to its width) */
    NK_OVERLINE,
    NK_UNDERLINE,
    NK_BRACE,     /* \overbrace / \underbrace (NF_UNDER): cp over / under body */
    NK_LEFTRIGHT, /* \left cp body \right cp2; NK_MIDDLE nodes in body */
    NK_MIDDLE,
    NK_BIGDELIM,  /* \big( : cp, amount = height in em */
    NK_SPACE,     /* amount em */
    NK_STYLE,     /* \displaystyle ...: style */
    NK_ARRAY,     /* cells (NK_CELL) in body; str = column alignments; cp / cp2 delimiters */
    NK_CELL,
    NK_BOXED,
    NK_PHANTOM,   /* NF_HPHANTOM / NF_VPHANTOM keep only width / height */
    NK_NOT,       /* body with a slash over it */
} NodeKind;

enum {
    NF_LARGE    = 1 << 0,  /* large operator (\sum, \int) */
    NF_LIMITS   = 1 << 1,  /* limits above / below in display style */
    NF_WIDE     = 1 << 2,
    NF_UNDER    = 1 << 3,
    NF_ROWEND   = 1 << 4,  /* last cell of a row */
    NF_ALIGN    = 1 << 5,  /* array: aligned rows (rl pairs, \jot between rows) */
    NF_HPHANTOM = 1 << 6,
    NF_VPHANTOM = 1 << 7,
    NF_SMALL    = 1 << 8,  /* array: smallmatrix / substack */
};

typedef struct Node {
    uint8_t kind, cls, limits; /* limits: 0 auto, 1 \limits, 2 \nolimits */
    int8_t style;              /* NK_STYLE; forced style of NK_FRAC / NK_ARRAY cells; -1 none */
    uint16_t flags;
    uint8_t eff;               /* class after the Bin rules (layout) */
    uint32_t cp, cp2;
    float amount;
    const char *str;
    uint32_t len;
    struct Node *body, *body2, *sub, *sup, *next;
} Node;

typedef struct Chunk { struct Chunk *next; int used; Node nodes[128]; } Chunk;

typedef struct P {
    const char *s;
    size_t i, n;
    int depth;
    Chunk *chunks;
    char specs[128];  /* array column specs (l / c / r letters) */
    size_t specs_used;
    bool oom;
} P;

static Node *new_node(P *p, int kind, int cls)
{
    if (!p->chunks || p->chunks->used == (int)SDL_arraysize(p->chunks->nodes)) {
        Chunk *c = (Chunk *)SDL_malloc(sizeof(Chunk));
        if (!c) { p->oom = true; return NULL; }
        c->next = p->chunks;
        c->used = 0;
        p->chunks = c;
    }
    Node *nd = &p->chunks->nodes[p->chunks->used++];
    SDL_zerop(nd);
    nd->kind = (uint8_t)kind;
    nd->cls = (uint8_t)cls;
    nd->style = -1;
    nd->amount = 1;
    return nd;
}

static void free_chunks(P *p)
{
    for (Chunk *c = p->chunks, *n; c; c = n) { n = c->next; SDL_free(c); }
    p->chunks = NULL;
}

/* Math alphabets (\mathbf, \mathcal, ...); letters are italic by default. */
enum { A_ITALIC, A_UPRIGHT, A_BOLD, A_BOLDITALIC, A_BB, A_CAL, A_FRAK, A_SF, A_TT };

typedef struct Ctx { uint8_t alpha; } Ctx;

static uint32_t map_alpha(uint32_t c, int alpha)
{
    const bool up = c >= 'A' && c <= 'Z', lo = c >= 'a' && c <= 'z', dg = c >= '0' && c <= '9';
    switch (alpha) {
    case A_ITALIC:
        if (c == 'h') return 0x210E;
        if (up) return 0x1D434 + (c - 'A');
        if (lo) return 0x1D44E + (c - 'a');
        if (c >= 0x3B1 && c <= 0x3C9) return 0x1D6FC + (c - 0x3B1); /* lower-case Greek */
        switch (c) {
        case 0x3F5: return 0x1D716; case 0x3D1: return 0x1D717; case 0x3F0: return 0x1D718;
        case 0x3D5: return 0x1D719; case 0x3F1: return 0x1D71A; case 0x3D6: return 0x1D71B;
        default: return c;
        }
    case A_BOLD:
        if (up) return 0x1D400 + (c - 'A');
        if (lo) return 0x1D41A + (c - 'a');
        if (dg) return 0x1D7CE + (c - '0');
        return c;
    case A_BOLDITALIC:
        if (up) return 0x1D468 + (c - 'A');
        if (lo) return 0x1D482 + (c - 'a');
        if (dg) return 0x1D7CE + (c - '0');
        if (c >= 0x3B1 && c <= 0x3C9) return 0x1D736 + (c - 0x3B1);
        return c;
    case A_BB: {
        static const char ex[] = "CHNPQRZ";
        static const uint32_t ex_cp[] = {0x2102, 0x210D, 0x2115, 0x2119, 0x211A, 0x211D, 0x2124};
        for (int i = 0; ex[i]; ++i) if ((uint32_t)ex[i] == c) return ex_cp[i];
        if (up) return 0x1D538 + (c - 'A');
        if (lo) return 0x1D552 + (c - 'a');
        if (dg) return 0x1D7D8 + (c - '0');
        return c;
    }
    case A_CAL: {
        static const char ex[] = "BEFHILMRego";
        static const uint32_t ex_cp[] = {0x212C, 0x2130, 0x2131, 0x210B, 0x2110, 0x2112, 0x2133, 0x211B,
                                         0x212F, 0x210A, 0x2134};
        for (int i = 0; ex[i]; ++i) if ((uint32_t)ex[i] == c) return ex_cp[i];
        if (up) return 0x1D49C + (c - 'A');
        if (lo) return 0x1D4B6 + (c - 'a');
        return c;
    }
    case A_FRAK: {
        static const char ex[] = "CHIRZ";
        static const uint32_t ex_cp[] = {0x212D, 0x210C, 0x2111, 0x211C, 0x2128};
        for (int i = 0; ex[i]; ++i) if ((uint32_t)ex[i] == c) return ex_cp[i];
        if (up) return 0x1D504 + (c - 'A');
        if (lo) return 0x1D51E + (c - 'a');
        return c;
    }
    case A_SF:
        if (up) return 0x1D5A0 + (c - 'A');
        if (lo) return 0x1D5BA + (c - 'a');
        if (dg) return 0x1D7E2 + (c - '0');
        return c;
    case A_TT:
        if (up) return 0x1D670 + (c - 'A');
        if (lo) return 0x1D68A + (c - 'a');
        if (dg) return 0x1D7F6 + (c - '0');
        return c;
    default:
        return c;
    }
}

static Node *char_node(P *p, uint32_t cp, int cls, const Ctx *c)
{
    Node *nd = new_node(p, NK_CHAR, cls);
    if (!nd) return NULL;
    nd->cp = c ? map_alpha(cp, c->alpha) : cp;
    nd->cp2 = cp;
    return nd;
}

/* ------------------------------------------------------------ parser -- */

enum {
    STOP_BRACE   = 1 << 0, /* at '}' (consumed) */
    STOP_BRACKET = 1 << 1, /* at ']' (consumed): \sqrt[..] */
    STOP_RIGHT   = 1 << 2, /* at \right or \middle (not consumed) */
    STOP_CELL    = 1 << 3, /* at &, \\ or \end (not consumed) */
    STOP_PEEK    = 1 << 4, /* with STOP_CELL: also at '}' (not consumed) */
};

static void skip_space(P *p)
{
    while (p->i < p->n) {
        char c = p->s[p->i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') { p->i++; continue; }
        if (c == '%') { /* comment to the end of the line */
            while (p->i < p->n && p->s[p->i] != '\n') p->i++;
            continue;
        }
        break;
    }
}

/* \name: the name's length (letters, or one other character). */
static size_t command_len(const P *p, size_t at)
{
    size_t k = at;
    while (k < p->n && SDL_isalpha((unsigned char)p->s[k])) k++;
    if (k == at && k < p->n) k++;
    return k - at;
}

/* Whether the command \lit starts at p->i. */
static bool at_command(const P *p, const char *lit)
{
    const size_t n = SDL_strlen(lit);
    if (p->i + 1 + n > p->n || p->s[p->i] != '\\' || SDL_strncmp(p->s + p->i + 1, lit, n) != 0) return false;
    return p->i + 1 + n == p->n || !SDL_isalpha((unsigned char)p->s[p->i + 1 + n]);
}

/* Raw text of a {group}: [*a, *b). */
static bool raw_arg(P *p, size_t *a, size_t *b)
{
    skip_space(p);
    if (p->i >= p->n || p->s[p->i] != '{') return false;
    size_t k = ++p->i;
    int depth = 1;
    while (k < p->n && depth) {
        if (p->s[k] == '\\' && k + 1 < p->n) { k += 2; continue; }
        if (p->s[k] == '{') depth++;
        else if (p->s[k] == '}') depth--;
        if (depth) k++;
    }
    *a = p->i;
    *b = SDL_min(k, p->n);
    p->i = k < p->n ? k + 1 : p->n;
    return true;
}

static Node *parse_list(P *p, Ctx c, int stop);
static Node *parse_atom(P *p, Ctx *c, Node *last);

/* A {group} or a single token, as a list. */
static Node *parse_arg(P *p, Ctx c)
{
    skip_space(p);
    if (p->i >= p->n) return NULL;
    if (p->s[p->i] == '{') {
        p->i++;
        return parse_list(p, c, STOP_BRACE);
    }
    if (p->s[p->i] == '}') return NULL;
    Node *n = parse_atom(p, &c, NULL);
    /* A single token with scripts after it stays apart: \frac12^2 */
    return n;
}

static Node *group(P *p, Node *body, int cls)
{
    Node *g = new_node(p, NK_GROUP, cls);
    if (g) g->body = body;
    return g;
}

/* \left( \right] \big\{ ...: a delimiter (0 = none, from "."). */
static uint32_t parse_delim(P *p)
{
    skip_space(p);
    if (p->i >= p->n) return 0;
    char ch = p->s[p->i];
    if (ch == '\\') {
        const size_t at = p->i + 1, n = command_len(p, at);
        const char *name = p->s + at;
        p->i = at + n;
#define IS(lit) (n == sizeof(lit) - 1 && SDL_strncmp(name, lit, n) == 0)
        if (IS("{") || IS("lbrace")) return '{';
        if (IS("}") || IS("rbrace")) return '}';
        if (IS("|") || IS("Vert") || IS("lVert") || IS("rVert")) return 0x2016;
        if (IS("vert") || IS("lvert") || IS("rvert") || IS("mid")) return '|';
        if (IS("langle")) return 0x27E8;
        if (IS("rangle")) return 0x27E9;
        if (IS("lfloor")) return 0x230A;
        if (IS("rfloor")) return 0x230B;
        if (IS("lceil")) return 0x2308;
        if (IS("rceil")) return 0x2309;
        if (IS("lbrack")) return '[';
        if (IS("rbrack")) return ']';
        if (IS("backslash")) return '\\';
        if (IS("uparrow")) return 0x2191;
        if (IS("downarrow")) return 0x2193;
        if (IS("updownarrow")) return 0x2195;
        if (IS("Uparrow")) return 0x21D1;
        if (IS("Downarrow")) return 0x21D3;
        if (IS("Updownarrow")) return 0x21D5;
        if (IS("lgroup")) return 0x27EE;
        if (IS("rgroup")) return 0x27EF;
        if (IS("lmoustache")) return 0x23B0;
        if (IS("rmoustache")) return 0x23B1;
#undef IS
        return 0;
    }
    if ((unsigned char)ch >= 0x80) return utf8_next(p->s, p->n, &p->i);
    p->i++;
    switch (ch) {
    case '.': return 0;
    case '<': return 0x27E8;
    case '>': return 0x27E9;
    default: return (uint32_t)(unsigned char)ch;
    }
}

/* A TeX dimension ("3mu", "-1em", "2pt", "0.5ex") in em. */
static float parse_dimen(const char *s, size_t n)
{
    size_t i = 0;
    while (i < n && s[i] == ' ') i++;
    float sign = 1;
    if (i < n && (s[i] == '-' || s[i] == '+')) { if (s[i] == '-') sign = -1; i++; }
    float v = 0, frac = 0;
    while (i < n && SDL_isdigit((unsigned char)s[i])) v = v * 10 + (float)(s[i++] - '0');
    if (i < n && s[i] == '.') {
        i++;
        float k = 0.1f;
        while (i < n && SDL_isdigit((unsigned char)s[i])) { frac += k * (float)(s[i++] - '0'); k *= 0.1f; }
    }
    v += frac;
    while (i < n && s[i] == ' ') i++;
    float unit = 1;
    if (i + 1 < n || i + 2 <= n) {
        if (i + 2 <= n) {
            const char *u = s + i;
            if (!SDL_strncmp(u, "mu", 2)) unit = 1.0f / 18;
            else if (!SDL_strncmp(u, "ex", 2)) unit = 0.43f;
            else if (!SDL_strncmp(u, "pt", 2)) unit = 0.1f;
            else if (!SDL_strncmp(u, "px", 2)) unit = 0.0625f;
            else if (!SDL_strncmp(u, "mm", 2)) unit = 0.2845f;
            else if (!SDL_strncmp(u, "cm", 2)) unit = 2.845f;
            else if (!SDL_strncmp(u, "in", 2)) unit = 7.227f;
        }
    }
    return sign * v * unit;
}

/* A kern argument: {dim} or a bare dimension up to a space / backslash. */
static float parse_dimen_arg(P *p)
{
    size_t a, b;
    if (raw_arg(p, &a, &b)) return parse_dimen(p->s + a, b - a);
    skip_space(p);
    size_t k = p->i;
    while (k < p->n && (SDL_isalnum((unsigned char)p->s[k]) || p->s[k] == '.' || p->s[k] == '-')) k++;
    float v = parse_dimen(p->s + p->i, k - p->i);
    p->i = k;
    return v;
}

static Node *space(P *p, float em)
{
    Node *nd = new_node(p, NK_SPACE, C_NONE);
    if (nd) nd->amount = em;
    return nd;
}

static Node *run(P *p, const char *s, size_t n, int cls)
{
    Node *nd = new_node(p, NK_RUN, cls);
    if (nd) { nd->str = s; nd->len = (uint32_t)n; }
    return nd;
}

static void append(Node **head, Node **tail, Node *n)
{
    if (!n) return;
    if (*tail) (*tail)->next = n;
    else *head = n;
    *tail = n;
    while ((*tail)->next) *tail = (*tail)->next;
}

/* \text{...}: text runs, with $..$ math inside parsed as math. */
static Node *parse_text(P *p, size_t a, size_t b)
{
    Node *head = NULL, *tail = NULL;
    size_t k = a, start = a;
    while (k < b) {
        char ch = p->s[k];
        if (ch == '$' || ch == '\\' || ch == '{' || ch == '}') {
            if (k > start) {
                Node *t = new_node(p, NK_TEXT, C_ORD);
                if (t) { t->str = p->s + start; t->len = (uint32_t)(k - start); }
                append(&head, &tail, t);
            }
            if (ch == '$') {
                size_t e = k + 1;
                while (e < b && p->s[e] != '$') e++;
                const size_t save_i = p->i, save_n = p->n;
                p->i = k + 1;
                p->n = e;
                Ctx c = {A_ITALIC};
                append(&head, &tail, group(p, parse_list(p, c, 0), C_ORD));
                p->i = save_i;
                p->n = save_n;
                k = e < b ? e + 1 : b;
            } else if (ch == '\\' && k + 1 < b) {
                size_t at = k + 1, e = at;
                while (e < b && SDL_isalpha((unsigned char)p->s[e])) e++;
                if (e == at) { /* \{ \$ \% ... literal; "\ " "\," space */
                    Node *t = new_node(p, NK_TEXT, C_ORD);
                    if (t) { t->str = p->s + at; t->len = 1; }
                    if (p->s[at] == ',' || p->s[at] == ';' || p->s[at] == ':' || p->s[at] == '!') {
                        if (t) t->str = " ";
                    }
                    append(&head, &tail, t);
                    k = at + 1;
                } else {
                    k = e; /* \textbf{..}, \emph{..}: the text inside, plain */
                }
            } else {
                k++;
            }
            start = k;
            continue;
        }
        k++;
    }
    if (b > start) {
        Node *t = new_node(p, NK_TEXT, C_ORD);
        if (t) { t->str = p->s + start; t->len = (uint32_t)(b - start); }
        append(&head, &tail, t);
    }
    return group(p, head, C_ORD);
}

/* Rows of cells up to \end{..}, the end, or a '}' (\substack). */
static Node *parse_cells(P *p, Ctx c, bool brace_end)
{
    Node *head = NULL, *tail = NULL;
    for (;;) {
        Node *cell = new_node(p, NK_CELL, C_ORD);
        if (!cell) break;
        cell->body = parse_list(p, c, STOP_CELL | (brace_end ? STOP_PEEK : 0));
        append(&head, &tail, cell);
        skip_space(p);
        if (p->i >= p->n) { cell->flags |= NF_ROWEND; break; }
        if (p->s[p->i] == '&') { p->i++; continue; }
        if (p->s[p->i] == '\\' && p->i + 1 < p->n && p->s[p->i + 1] == '\\') {
            p->i += 2;
            cell->flags |= NF_ROWEND;
            skip_space(p);
            if (p->i < p->n && p->s[p->i] == '[') { /* \\[2pt] */
                while (p->i < p->n && p->s[p->i] != ']') p->i++;
                if (p->i < p->n) p->i++;
            }
            continue;
        }
        cell->flags |= NF_ROWEND;
        if (brace_end) {
            if (p->i < p->n && p->s[p->i] == '}') p->i++;
        } else if (at_command(p, "end")) {
            p->i += 4;
            size_t a, b;
            raw_arg(p, &a, &b);
        }
        break;
    }
    /* A last row that is one empty cell came from a trailing \\. */
    Node *prev_end = NULL, *last_row = head;
    for (Node *n = head; n; n = n->next) {
        if ((n->flags & NF_ROWEND) && n->next) { prev_end = n; last_row = n->next; }
    }
    if (prev_end && last_row == tail && !tail->body) prev_end->next = NULL;
    return head;
}

static Node *parse_env(P *p, Ctx c, const char *name, size_t n)
{
#define ENV(lit) (n == sizeof(lit) - 1 && SDL_strncmp(name, lit, n) == 0)
    Node *a = new_node(p, NK_ARRAY, C_INNER);
    if (!a) return NULL;
    a->style = 1; /* text style cells */
    a->str = "c";
    a->amount = 1.0f; /* column gap, em */
    if (ENV("pmatrix")) { a->cp = '('; a->cp2 = ')'; }
    else if (ENV("bmatrix")) { a->cp = '['; a->cp2 = ']'; }
    else if (ENV("Bmatrix")) { a->cp = '{'; a->cp2 = '}'; }
    else if (ENV("vmatrix")) { a->cp = '|'; a->cp2 = '|'; }
    else if (ENV("Vmatrix")) { a->cp = 0x2016; a->cp2 = 0x2016; }
    else if (ENV("smallmatrix")) { a->style = 2; a->flags |= NF_SMALL; a->amount = 0.5f; }
    else if (ENV("cases") || ENV("dcases")) { a->cp = '{'; a->str = "ll"; if (ENV("dcases")) a->style = 0; }
    else if (ENV("rcases")) { a->cp2 = '}'; a->str = "ll"; }
    else if (ENV("aligned") || ENV("align") || ENV("align*") || ENV("split") || ENV("alignat") ||
             ENV("alignat*") || ENV("alignedat") || ENV("eqnarray") || ENV("eqnarray*") || ENV("flalign") ||
             ENV("flalign*")) {
        a->str = "rl";
        a->style = 0;
        a->flags |= NF_ALIGN;
        if (ENV("alignat") || ENV("alignat*") || ENV("alignedat")) { size_t x, y; raw_arg(p, &x, &y); }
        if (ENV("eqnarray") || ENV("eqnarray*")) a->str = "rcl";
    } else if (ENV("gather") || ENV("gather*") || ENV("gathered") || ENV("equation") || ENV("equation*") ||
               ENV("multline") || ENV("multline*")) {
        a->style = 0;
        a->flags |= NF_ALIGN;
    } else if (ENV("array") || ENV("darray") || ENV("subarray")) {
        size_t x = 0, y = 0;
        if (raw_arg(p, &x, &y)) {
            /* Keep the l / c / r letters of the column spec. */
            char *spec = p->specs + p->specs_used;
            size_t k = 0;
            const size_t room = sizeof(p->specs) - p->specs_used;
            for (size_t i = x; i < y && k + 1 < room; ++i) {
                const char ch = p->s[i];
                if (ch == '{') { /* @{..}, p{..}: skipped */
                    int d = 1;
                    while (i + 1 < y && d) { i++; d += p->s[i] == '{' ? 1 : p->s[i] == '}' ? -1 : 0; }
                    continue;
                }
                if (ch == 'l' || ch == 'c' || ch == 'r') spec[k++] = ch;
            }
            if (k > 0 && room > 1) {
                spec[k] = 0;
                p->specs_used += k + 1;
                a->str = spec;
            }
        }
        if (ENV("darray")) a->style = 0;
        if (ENV("subarray")) { a->style = 2; a->flags |= NF_SMALL; a->amount = 0.5f; }
    }
#undef ENV
    a->body = parse_cells(p, c, false);
    return a;
}

static Node *frac(P *p, Ctx c, float rule, int style, uint32_t l, uint32_t r)
{
    Node *f = new_node(p, NK_FRAC, C_ORD);
    if (!f) return NULL;
    f->amount = rule;
    f->style = (int8_t)style;
    f->cp = l;
    f->cp2 = r;
    f->body = parse_arg(p, c);
    f->body2 = parse_arg(p, c);
    if (l || r) f->cls = C_INNER;
    return f;
}

static int big_op_limits(uint32_t cp)
{
    /* Integrals keep their limits at the side, like TeX. */
    return (cp >= 0x222B && cp <= 0x2233) || cp == 0x2A0C ? 0 : NF_LIMITS;
}

static Node *parse_command(P *p, Ctx *c, Node *last)
{
    const size_t at = p->i + 1;
    const size_t n = command_len(p, at);
    const char *name = p->s + at;
    p->i = at + n;
#define IS(lit) (n == sizeof(lit) - 1 && SDL_strncmp(name, lit, n) == 0)
    if (n == 0) return NULL;
    if (n == 1 && !SDL_isalpha((unsigned char)name[0])) {
        switch (name[0]) {
        case ',': return space(p, 3.0f / 18);
        case ':': case '>': return space(p, 4.0f / 18);
        case ';': return space(p, 5.0f / 18);
        case '!': return space(p, -3.0f / 18);
        case ' ': return space(p, 1.0f / 3);
        case '\\': return NULL; /* a line break outside rows */
        case '{': return char_node(p, '{', C_OPEN, NULL);
        case '}': return char_node(p, '}', C_CLOSE, NULL);
        case '|': return char_node(p, 0x2016, C_ORD, NULL);
        default: return char_node(p, (unsigned char)name[0], C_ORD, NULL); /* \% \$ \# \& \_ */
        }
    }
    if (IS("quad")) return space(p, 1);
    if (IS("qquad")) return space(p, 2);
    if (IS("enspace")) return space(p, 0.5f);
    if (IS("thinspace")) return space(p, 3.0f / 18);
    if (IS("medspace")) return space(p, 4.0f / 18);
    if (IS("thickspace")) return space(p, 5.0f / 18);
    if (IS("negthinspace")) return space(p, -3.0f / 18);
    if (IS("negmedspace")) return space(p, -4.0f / 18);
    if (IS("negthickspace")) return space(p, -5.0f / 18);
    if (IS("hspace") || IS("kern") || IS("mkern") || IS("hskip") || IS("mskip") || IS("mspace")) {
        if (p->i < p->n && p->s[p->i] == '*') p->i++;
        return space(p, parse_dimen_arg(p));
    }
    if (IS("displaystyle") || IS("textstyle") || IS("scriptstyle") || IS("scriptscriptstyle")) {
        Node *s = new_node(p, NK_STYLE, C_NONE);
        if (s) s->style = (int8_t)(IS("displaystyle") ? 0 : IS("textstyle") ? 1 : IS("scriptstyle") ? 2 : 3);
        return s;
    }
    if (IS("limits") || IS("nolimits")) {
        if (last) last->limits = IS("limits") ? 1 : 2;
        return NULL;
    }
    if (IS("nonumber") || IS("notag") || IS("allowbreak") || IS("nobreak") || IS("relax") || IS("strut")) return NULL;
    if (IS("label") || IS("tag") || IS("tag*") || IS("color") || IS("begingroup") || IS("endgroup")) {
        size_t a, b;
        if (p->i < p->n && p->s[p->i] == '*') p->i++;
        if (!IS("begingroup") && !IS("endgroup")) raw_arg(p, &a, &b);
        return NULL;
    }
    if (IS("textcolor") || IS("colorbox")) {
        size_t a, b;
        raw_arg(p, &a, &b);
        return group(p, parse_arg(p, *c), C_ORD);
    }
    if (IS("left")) {
        Node *lr = new_node(p, NK_LEFTRIGHT, C_INNER);
        if (!lr) return NULL;
        lr->cp = parse_delim(p);
        Node *head = NULL, *tail = NULL;
        for (;;) {
            append(&head, &tail, parse_list(p, *c, STOP_RIGHT));
            if (at_command(p, "middle")) {
                p->i += 7;
                Node *m = new_node(p, NK_MIDDLE, C_ORD);
                if (m) m->cp = parse_delim(p);
                append(&head, &tail, m);
                continue;
            }
            if (at_command(p, "right")) {
                p->i += 6;
                lr->cp2 = parse_delim(p);
            }
            break;
        }
        lr->body = head;
        return lr;
    }
    if (IS("right") || IS("middle")) { parse_delim(p); return NULL; }
    if (IS("big") || IS("Big") || IS("bigg") || IS("Bigg") || IS("bigl") || IS("Bigl") || IS("biggl") ||
        IS("Biggl") || IS("bigr") || IS("Bigr") || IS("biggr") || IS("Biggr") || IS("bigm") || IS("Bigm") ||
        IS("biggm") || IS("Biggm")) {
        Node *d = new_node(p, NK_BIGDELIM, C_ORD);
        if (!d) return NULL;
        const char last_ch = name[n - 1];
        const bool gg = n >= 4 && (name[3] == 'g');
        d->amount = name[0] == 'B' ? (gg ? 3.0f : 1.8f) : (gg ? 2.4f : 1.2f);
        d->cls = last_ch == 'l' ? C_OPEN : last_ch == 'r' ? C_CLOSE : last_ch == 'm' ? C_REL : C_ORD;
        d->cp = parse_delim(p);
        return d;
    }
    if (IS("frac") || IS("cfrac")) return frac(p, *c, 1, IS("cfrac") ? 0 : -1, 0, 0);
    if (IS("dfrac")) return frac(p, *c, 1, 0, 0, 0);
    if (IS("tfrac")) return frac(p, *c, 1, 1, 0, 0);
    if (IS("binom")) return frac(p, *c, 0, -1, '(', ')');
    if (IS("dbinom")) return frac(p, *c, 0, 0, '(', ')');
    if (IS("tbinom")) return frac(p, *c, 0, 1, '(', ')');
    if (IS("sqrt")) {
        Node *r = new_node(p, NK_SQRT, C_ORD);
        if (!r) return NULL;
        skip_space(p);
        if (p->i < p->n && p->s[p->i] == '[') {
            p->i++;
            r->body2 = parse_list(p, *c, STOP_BRACKET);
        }
        r->body = parse_arg(p, *c);
        return r;
    }
    if (IS("text") || IS("textrm") || IS("textnormal") || IS("mbox") || IS("textup") || IS("textsf") ||
        IS("texttt") || IS("textit") || IS("textbf") || IS("emph") || IS("hbox") || IS("textmd")) {
        size_t a = 0, b = 0;
        if (raw_arg(p, &a, &b)) return parse_text(p, a, b);
        return NULL;
    }
    {
        int alpha = -1;
        if (IS("mathrm") || IS("mathup") || IS("rm")) alpha = A_UPRIGHT;
        else if (IS("mathit") || IS("mathnormal") || IS("it")) alpha = A_ITALIC;
        else if (IS("mathbf") || IS("bf") || IS("mathbfup")) alpha = A_BOLD;
        else if (IS("boldsymbol") || IS("bm") || IS("mathbfit")) alpha = A_BOLDITALIC;
        else if (IS("mathbb") || IS("Bbb") || IS("bbb")) alpha = A_BB;
        else if (IS("mathcal") || IS("mathscr") || IS("cal") || IS("scr")) alpha = A_CAL;
        else if (IS("mathfrak") || IS("frak")) alpha = A_FRAK;
        else if (IS("mathsf") || IS("sf") || IS("mathsfup")) alpha = A_SF;
        else if (IS("mathtt") || IS("tt")) alpha = A_TT;
        if (alpha >= 0) {
            /* \rm, \bf ...: switches for the rest of the group. */
            if (IS("rm") || IS("it") || IS("bf") || IS("cal") || IS("scr") || IS("frak") || IS("sf") || IS("tt")) {
                c->alpha = (uint8_t)alpha;
                return NULL;
            }
            Ctx inner = *c;
            inner.alpha = (uint8_t)alpha;
            return group(p, parse_arg(p, inner), C_ORD);
        }
    }
    if (IS("operatorname") || IS("operatornamewithlimits") || IS("mathop")) {
        bool star = p->i < p->n && p->s[p->i] == '*';
        if (star) p->i++;
        Ctx inner = *c;
        if (!IS("mathop")) inner.alpha = A_UPRIGHT;
        Node *g = group(p, parse_arg(p, inner), C_OP);
        if (g) {
            if (star || IS("operatornamewithlimits")) g->flags |= NF_LIMITS;
            if (IS("mathop")) g->flags |= NF_LIMITS;
        }
        return g;
    }
    if (IS("mathord") || IS("mathbin") || IS("mathrel") || IS("mathopen") || IS("mathclose") ||
        IS("mathpunct") || IS("mathinner")) {
        int cls = IS("mathord") ? C_ORD : IS("mathbin") ? C_BIN : IS("mathrel") ? C_REL : IS("mathopen") ? C_OPEN
                : IS("mathclose") ? C_CLOSE : IS("mathpunct") ? C_PUNCT : C_INNER;
        return group(p, parse_arg(p, *c), cls);
    }
    {
        static const struct { const char *name; uint32_t cp; bool wide; } ACC[] = {
            {"acute", 0x301, false}, {"bar", 0x304, false}, {"breve", 0x306, false}, {"check", 0x30C, false},
            {"ddddot", 0x20DC, false}, {"dddot", 0x20DB, false}, {"ddot", 0x308, false}, {"dot", 0x307, false},
            {"grave", 0x300, false}, {"hat", 0x302, false}, {"mathring", 0x30A, false},
            {"tilde", 0x303, false}, {"vec", 0x20D7, false}, {"widecheck", 0x30C, true}, {"widehat", 0x302, true},
            {"widetilde", 0x303, true},
        };
        for (size_t k = 0; k < SDL_arraysize(ACC); ++k) {
            if (SDL_strlen(ACC[k].name) != n || SDL_strncmp(ACC[k].name, name, n) != 0) continue;
            Node *a = new_node(p, NK_ACCENT, C_ORD);
            if (!a) return NULL;
            a->cp = ACC[k].cp;
            if (ACC[k].wide) a->flags |= NF_WIDE;
            a->body = parse_arg(p, *c);
            return a;
        }
    }
    if (IS("overline") || IS("underline")) {
        Node *o = new_node(p, IS("overline") ? NK_OVERLINE : NK_UNDERLINE, C_ORD);
        if (o) o->body = parse_arg(p, *c);
        return o;
    }
    if (IS("overbrace") || IS("underbrace") || IS("overbracket") || IS("underbracket") || IS("overparen") ||
        IS("underparen") || IS("overrightarrow") || IS("overleftarrow") || IS("overleftrightarrow") ||
        IS("underrightarrow") || IS("underleftarrow") || IS("underleftrightarrow")) {
        Node *b = new_node(p, NK_BRACE, C_ORD);
        if (!b) return NULL;
        const bool under = name[0] == 'u';
        const char *tail = name + (under ? 5 : 4);
        const size_t tn = n - (under ? 5 : 4);
#define TAIL(lit) (tn == sizeof(lit) - 1 && SDL_strncmp(tail, lit, tn) == 0)
        b->cp = TAIL("brace") ? (under ? 0x23DF : 0x23DE) : TAIL("bracket") ? (under ? 0x23B5 : 0x23B4)
              : TAIL("paren") ? (under ? 0x23DD : 0x23DC) : TAIL("rightarrow") ? 0x2192
              : TAIL("leftarrow") ? 0x2190 : 0x2194;
#undef TAIL
        if (under) b->flags |= NF_UNDER;
        b->limits = 1;
        b->body = parse_arg(p, *c);
        return b;
    }
    if (IS("overset") || IS("underset") || IS("stackrel")) {
        Node *script = parse_arg(p, *c);
        Node *base = parse_arg(p, *c);
        int cls = IS("stackrel") ? C_REL : (base && !base->next && base->kind == NK_CHAR) ? base->cls : C_ORD;
        Node *g = group(p, base, cls);
        if (g) {
            g->limits = 1;
            if (IS("underset")) g->sub = script;
            else g->sup = script;
        }
        return g;
    }
    if (IS("begin")) {
        size_t a = 0, b = 0;
        if (!raw_arg(p, &a, &b)) return NULL;
        return parse_env(p, *c, p->s + a, b - a);
    }
    if (IS("end")) { size_t a, b; raw_arg(p, &a, &b); return NULL; }
    if (IS("substack")) {
        skip_space(p);
        if (p->i >= p->n || p->s[p->i] != '{') return NULL;
        p->i++;
        Node *a = new_node(p, NK_ARRAY, C_ORD);
        if (!a) return NULL;
        a->str = "c";
        a->style = 2;
        a->flags |= NF_SMALL;
        a->body = parse_cells(p, *c, true);
        return a;
    }
    if (IS("boxed") || IS("fbox")) {
        Node *b = new_node(p, NK_BOXED, C_ORD);
        if (b) {
            if (IS("fbox")) { size_t x, y; if (raw_arg(p, &x, &y)) b->body = parse_text(p, x, y); }
            else b->body = parse_arg(p, *c);
        }
        return b;
    }
    if (IS("phantom") || IS("hphantom") || IS("vphantom")) {
        Node *ph = new_node(p, NK_PHANTOM, C_ORD);
        if (ph) {
            if (IS("hphantom")) ph->flags |= NF_HPHANTOM;
            if (IS("vphantom")) ph->flags |= NF_VPHANTOM;
            ph->body = parse_arg(p, *c);
        }
        return ph;
    }
    if (IS("not")) {
        skip_space(p);
        static const struct { const char *name; uint32_t from, to; } NEG[] = {
            {"in", 0x2208, 0x2209}, {"equiv", 0x2261, 0x2262}, {"subset", 0x2282, 0x2284}, {"supset", 0x2283, 0x2285},
            {"subseteq", 0x2286, 0x2288}, {"supseteq", 0x2287, 0x2289}, {"le", 0x2264, 0x2270}, {"leq", 0x2264, 0x2270},
            {"ge", 0x2265, 0x2271}, {"geq", 0x2265, 0x2271}, {"sim", 0x223C, 0x2241}, {"approx", 0x2248, 0x2249},
            {"cong", 0x2245, 0x2247}, {"mid", 0x2223, 0x2224}, {"parallel", 0x2225, 0x2226}, {"exists", 0x2203, 0x2204},
            {"ni", 0x220B, 0x220C}, {"simeq", 0x2243, 0x2244},
        };
        if (p->i < p->n && p->s[p->i] == '=') { p->i++; return char_node(p, 0x2260, C_REL, NULL); }
        if (p->i < p->n && p->s[p->i] == '<') { p->i++; return char_node(p, 0x226E, C_REL, NULL); }
        if (p->i < p->n && p->s[p->i] == '>') { p->i++; return char_node(p, 0x226F, C_REL, NULL); }
        if (p->i < p->n && p->s[p->i] == '\\') {
            const size_t at2 = p->i + 1, n2 = command_len(p, at2);
            for (size_t k = 0; k < SDL_arraysize(NEG); ++k) {
                if (SDL_strlen(NEG[k].name) == n2 && SDL_strncmp(NEG[k].name, p->s + at2, n2) == 0) {
                    p->i = at2 + n2;
                    return char_node(p, NEG[k].to, C_REL, NULL);
                }
            }
        }
        Node *x = new_node(p, NK_NOT, C_REL);
        if (x) {
            Ctx inner = *c;
            x->body = parse_atom(p, &inner, NULL);
            if (x->body) x->cls = x->body->cls;
        }
        return x;
    }
    if (IS("pmod") || IS("pod")) {
        Node *head = NULL, *tail = NULL;
        append(&head, &tail, space(p, 0.444f));
        append(&head, &tail, char_node(p, '(', C_OPEN, NULL));
        if (IS("pmod")) {
            append(&head, &tail, run(p, "mod", 3, C_ORD));
            append(&head, &tail, space(p, 0.333f));
        }
        append(&head, &tail, group(p, parse_arg(p, *c), C_ORD));
        append(&head, &tail, char_node(p, ')', C_CLOSE, NULL));
        return group(p, head, C_ORD);
    }
    if (IS("bmod")) return run(p, "mod", 3, C_BIN);
    if (IS("mod")) {
        Node *head = NULL, *tail = NULL;
        append(&head, &tail, space(p, 0.667f));
        append(&head, &tail, run(p, "mod", 3, C_ORD));
        append(&head, &tail, space(p, 0.333f));
        return group(p, head, C_ORD);
    }
    const Sym *sym = find_sym(name, n);
    if (!sym) { /* unknown: shown as written, so nothing is lost */
        Node *t = new_node(p, NK_TEXT, C_ORD);
        if (t) { t->str = p->s + at - 1; t->len = (uint32_t)(n + 1); }
        return t;
    }
    if (sym->kind == K_FUNC) {
        Node *f = run(p, sym->text, SDL_strlen(sym->text), C_OP);
        if (f && (IS("lim") || IS("liminf") || IS("limsup") || IS("max") || IS("min") || IS("sup") || IS("inf") ||
                  IS("det") || IS("gcd") || IS("Pr") || IS("argmax") || IS("argmin") || IS("injlim") || IS("projlim")))
            f->flags |= NF_LIMITS;
        return f;
    }
    size_t k = 0;
    const uint32_t cp = utf8_next(sym->text, SDL_strlen(sym->text), &k);
    switch (sym->kind) {
    case K_OP: return char_node(p, cp, C_BIN, NULL);
    case K_REL: return char_node(p, cp, C_REL, NULL);
    case K_OPEN: return char_node(p, cp, C_OPEN, NULL);
    case K_CLOSE: return char_node(p, cp, C_CLOSE, NULL);
    case K_PUNCT: return char_node(p, cp, C_PUNCT, NULL);
    case K_BIG: {
        Node *b = char_node(p, cp, C_OP, NULL);
        if (b) b->flags |= (uint16_t)(NF_LARGE | big_op_limits(cp));
        return b;
    }
    default: {
        /* Lower-case Greek is italic (in the default alphabet). */
        const bool greek = (cp >= 0x3B1 && cp <= 0x3C9) || cp == 0x3F5 || cp == 0x3D1 || cp == 0x3F0 ||
                           cp == 0x3D5 || cp == 0x3F1 || cp == 0x3D6;
        Ctx g = {(uint8_t)(c->alpha == A_BOLDITALIC || c->alpha == A_BOLD ? A_BOLDITALIC : A_ITALIC)};
        return char_node(p, cp, C_ORD, greek ? &g : NULL);
    }
    }
#undef IS
}

/* Class of a character typed as itself (UTF-8 or ASCII). */
static int char_class(uint32_t cp)
{
    switch (cp) {
    case '+': case 0x2212: case 0xB1: case 0xD7: case 0xF7: case 0x2217: case 0x22C5: case 0x2218: case 0x2219:
    case 0x2229: case 0x222A: case 0x2227: case 0x2228: case 0x2295: case 0x2297:
        return C_BIN;
    case '=': case '<': case '>': case ':': case 0x2260: case 0x2264: case 0x2265: case 0x2248: case 0x2261:
    case 0x2208: case 0x2209: case 0x2282: case 0x2283: case 0x2286: case 0x2287: case 0x2192: case 0x2190:
    case 0x21D2: case 0x21D4: case 0x2194: case 0x221D: case 0x223C: case 0x2245: case 0x226A: case 0x226B:
        return C_REL;
    case ',': case ';': return C_PUNCT;
    case '(': case '[': case 0x27E8: case 0x2308: case 0x230A: return C_OPEN;
    case ')': case ']': case '!': case '?': case 0x27E9: case 0x2309: case 0x230B: return C_CLOSE;
    default: return C_ORD;
    }
}

static Node *parse_atom_at(P *p, Ctx *c, Node *last);

/* Nesting is capped (\sqrt\sqrt\sqrt... nests without braces), so the
 * parse and the layout never run out of stack. */
static Node *parse_atom(P *p, Ctx *c, Node *last)
{
    if (p->depth > 48) { p->i = p->n; return NULL; }
    p->depth++;
    Node *n = parse_atom_at(p, c, last);
    p->depth--;
    return n;
}

static Node *parse_atom_at(P *p, Ctx *c, Node *last)
{
    skip_space(p);
    if (p->i >= p->n) return NULL;
    const char ch = p->s[p->i];
    if (ch == '\\') return parse_command(p, c, last);
    if (ch == '{') {
        p->i++;
        return group(p, parse_list(p, *c, STOP_BRACE), C_ORD);
    }
    if ((unsigned char)ch >= 0x80) {
        const uint32_t cp = utf8_next(p->s, p->n, &p->i);
        const bool greek = cp >= 0x3B1 && cp <= 0x3C9;
        return char_node(p, cp, char_class(cp), greek ? c : NULL);
    }
    p->i++;
    if (SDL_isalpha((unsigned char)ch)) return char_node(p, (unsigned char)ch, C_ORD, c);
    if (SDL_isdigit((unsigned char)ch)) {
        Ctx d = *c;
        if (d.alpha == A_ITALIC || d.alpha == A_CAL || d.alpha == A_FRAK) d.alpha = A_UPRIGHT;
        return char_node(p, (unsigned char)ch, C_ORD, &d);
    }
    switch (ch) {
    case '-': return char_node(p, 0x2212, C_BIN, NULL);
    case '*': return char_node(p, 0x2217, C_BIN, NULL);
    case '~': return space(p, 1.0f / 3);
    case '&': case '#': case '$': case '}': case '^': case '_': return NULL;
    default: return char_node(p, (unsigned char)ch, char_class((unsigned char)ch), NULL);
    }
}

static Node *parse_list(P *p, Ctx c, int stop)
{
    if (p->depth > 48) { p->i = p->n; return NULL; }
    p->depth++;
    Node *head = NULL, *tail = NULL, *last = NULL;
    while (p->i < p->n && !p->oom) {
        skip_space(p);
        if (p->i >= p->n) break;
        const char ch = p->s[p->i];
        if (ch == '}') {
            if (stop & STOP_PEEK) break;
            p->i++;
            if (stop & STOP_BRACE) break;
            continue;
        }
        if ((stop & STOP_BRACKET) && ch == ']') { p->i++; break; }
        if ((stop & STOP_CELL) && (ch == '&' || (ch == '\\' && p->i + 1 < p->n && p->s[p->i + 1] == '\\') ||
                                   at_command(p, "end"))) break;
        if ((stop & STOP_RIGHT) && (at_command(p, "right") || at_command(p, "middle"))) break;
        if (at_command(p, "over") || at_command(p, "atop") || at_command(p, "choose") ||
            at_command(p, "brace") || at_command(p, "brack")) {
            /* {a \over b}: what came before over the rest of the group. */
            const char k = p->s[p->i + 2];
            p->i += k == 'v' ? 5 : k == 't' ? 5 : k == 'h' ? 7 : 6;
            Node *f = new_node(p, NK_FRAC, C_ORD);
            if (!f) break;
            f->amount = k == 'v' ? 1.0f : 0.0f;
            f->cp = k == 'h' ? '(' : k == 'r' && p->s[p->i - 1] == 'e' ? '{' : k == 'r' ? '[' : 0;
            f->cp2 = f->cp == '(' ? ')' : f->cp == '{' ? '}' : f->cp == '[' ? ']' : 0;
            if (f->cp) f->cls = C_INNER;
            f->body = head;
            f->body2 = parse_list(p, c, stop);
            p->depth--;
            return f;
        }
        if (ch == '^' || ch == '_') {
            p->i++;
            Node *arg = parse_arg(p, c);
            if (!last || last->kind == NK_SPACE || last->kind == NK_STYLE) {
                last = group(p, NULL, C_ORD);
                append(&head, &tail, last);
                if (!last) continue;
            }
            Node **slot = ch == '^' ? &last->sup : &last->sub;
            if (!*slot) *slot = arg;
            else { Node *t = *slot; while (t->next) t = t->next; t->next = arg; }
            continue;
        }
        if (ch == '\'') { /* primes: superscript ′ ″ ‴ */
            int primes = 0;
            while (p->i < p->n && p->s[p->i] == '\'') { primes++; p->i++; }
            if (!last || last->kind == NK_SPACE || last->kind == NK_STYLE) {
                last = group(p, NULL, C_ORD);
                append(&head, &tail, last);
                if (!last) continue;
            }
            Node *pr = char_node(p, primes == 1 ? 0x2032 : primes == 2 ? 0x2033 : 0x2034, C_ORD, NULL);
            if (!last->sup) last->sup = pr;
            else { Node *t = last->sup; while (t->next) t = t->next; t->next = pr; }
            continue;
        }
        const size_t before = p->i;
        Node *nd = parse_atom(p, &c, last);
        if (nd) {
            append(&head, &tail, nd);
            last = tail;
        }
        if (p->i == before) p->i++; /* never stall */
    }
    p->depth--;
    return head;
}

/* The whole formula: rows (\\) and columns (&) at the top level make an
 * aligned block, as GitHub shows them. */
static Node *parse_formula(P *p, bool display)
{
    Ctx c = {A_ITALIC};
    Node *first = parse_list(p, c, STOP_CELL);
    if (p->i >= p->n) return first;
    /* More rows or columns: start again as an array. */
    p->i = 0;
    Node *a = new_node(p, NK_ARRAY, C_ORD);
    if (!a) return first;
    a->style = display ? 0 : 1;
    a->flags |= NF_ALIGN;
    a->str = "rl";
    a->body = parse_cells(p, c, false);
    bool cols = false;
    for (Node *n = a->body; n; n = n->next) if (!(n->flags & NF_ROWEND)) cols = true;
    if (!cols) a->str = "c";
    return a;
}

/* -------------------------------------------------------------- fonts -- */

enum { F_MATH, F_TEXT, F_COUNT };

typedef struct MathFont {
    const void *data;
    size_t size;
    hb_font_t *font;
    float upem;
    bool tried;
} MathFont;

static MathFont mfonts[F_COUNT];

/* Opened on the first formula; kept for the whole run. */
static bool font_open(int f)
{
    MathFont *m = &mfonts[f];
    if (m->tried) return m->font != NULL;
    m->tried = true;
    if (!asset_get(f == F_MATH ? ASSET_NOTO_MATH : ASSET_ROBOTO_REGULAR, &m->data, &m->size)) return false;
    hb_blob_t *blob = hb_blob_create((const char *)m->data, (unsigned)m->size, HB_MEMORY_MODE_READONLY, NULL, NULL);
    hb_face_t *face = hb_face_create(blob, 0);
    hb_blob_destroy(blob);
    m->font = hb_font_create(face);
    m->upem = (float)hb_face_get_upem(face);
    hb_face_destroy(face);
    if (m->upem <= 0) m->upem = 1000;
    return true;
}

static bool font_glyph(int f, uint32_t cp, hb_codepoint_t *g)
{
    return font_open(f) && hb_font_get_nominal_glyph(mfonts[f].font, cp, g) && *g != 0;
}

/* ------------------------------------------------------------- layout -- */

/* A glyph (pen position on its baseline) or a filled rectangle (x, y =
 * top-left), relative to the formula's baseline origin; y grows down. */
typedef struct Item {
    float x, y, w, h;
    MdvGlyphFont *gf;
    uint32_t glyph;
    float px;
    uint8_t font;
    bool rect;
} Item;

struct MathBox {
    float w, h, d;
    int count;
    Item items[];
};

typedef struct Box {
    float w, h, d;       /* h above the baseline, d below */
    int first, last;     /* its items */
    float italic;        /* italic correction (single glyphs) */
    float attach;        /* top accent attachment x (single glyphs), else w / 2 */
    bool glyph;          /* a single character */
} Box;

typedef struct L {
    Item *items;
    int n, cap;
    float px;            /* text-style size */
    float script_pct, sscript_pct;
    bool oom;
} L;

typedef struct St { int s; bool cramped; } St; /* s: 0 display, 1 text, 2 script, 3 scriptscript */

enum { S_D, S_T, S_S, S_SS };

static float st_px(const L *l, St st)
{
    const float k = st.s == S_SS ? l->sscript_pct : st.s == S_S ? l->script_pct : 1.0f;
    /* Quarter pixels, so each size is one glyph font. */
    return SDL_roundf(l->px * k * 4) / 4;
}

/* A MATH constant at this style's size, in pixels. */
static float mc(const L *l, St st, hb_ot_math_constant_t k)
{
    return (float)hb_ot_math_get_constant(mfonts[F_MATH].font, k) * st_px(l, st) / mfonts[F_MATH].upem;
}

static St sup_style(St st) { St r = {st.s <= S_T ? S_S : S_SS, st.cramped}; return r; }
static St sub_style(St st) { St r = {st.s <= S_T ? S_S : S_SS, true}; return r; }
static St num_style(St st) { St r = {st.s == S_D ? S_T : st.s == S_T ? S_S : S_SS, st.cramped}; return r; }
static St den_style(St st) { St r = {st.s == S_D ? S_T : st.s == S_T ? S_S : S_SS, true}; return r; }
static St cramp(St st) { st.cramped = true; return st; }

static Item *push(L *l)
{
    if (l->n == l->cap) {
        int cap = l->cap ? l->cap * 2 : 64;
        Item *it = (Item *)SDL_realloc(l->items, (size_t)cap * sizeof(Item));
        if (!it) { l->oom = true; return NULL; }
        l->items = it;
        l->cap = cap;
    }
    Item *it = &l->items[l->n++];
    SDL_zerop(it);
    return it;
}

static Box empty_box(L *l)
{
    Box b;
    SDL_zero(b);
    b.first = b.last = l->n;
    b.attach = -1;
    return b;
}

static void move(L *l, const Box *b, float dx, float dy)
{
    for (int i = b->first; i < b->last; ++i) {
        l->items[i].x += dx;
        l->items[i].y += dy;
    }
}

static void rect(L *l, float x, float y, float w, float h)
{
    Item *it = push(l);
    if (!it) return;
    it->rect = true;
    it->x = x;
    it->y = y;
    it->w = w;
    it->h = h;
}

typedef struct Metrics { float w, h, d, ink_x, ink_w; } Metrics;

static Metrics glyph_metrics(int f, hb_codepoint_t g, float px)
{
    Metrics m;
    SDL_zero(m);
    if (!font_open(f)) return m;
    const float k = px / mfonts[f].upem;
    hb_glyph_extents_t ex;
    if (hb_font_get_glyph_extents(mfonts[f].font, g, &ex)) {
        m.h = (float)ex.y_bearing * k;
        m.d = -(float)(ex.y_bearing + ex.height) * k;
        m.ink_x = (float)ex.x_bearing * k;
        m.ink_w = (float)ex.width * k;
    }
    m.w = (float)hb_font_get_glyph_h_advance(mfonts[f].font, g) * k;
    return m;
}

/* One glyph at the pen origin. */
static Box glyph_box(L *l, int f, hb_codepoint_t g, float px)
{
    Box b = empty_box(l);
    const Metrics m = glyph_metrics(f, g, px);
    Item *it = push(l);
    if (it) {
        it->gf = mdv_glyph_font(mfonts[f].data, mfonts[f].size, px);
        it->glyph = g;
        it->px = px;
        it->font = (uint8_t)f;
    }
    b.last = l->n;
    b.w = m.w;
    b.h = SDL_max(m.h, 0.0f);
    b.d = SDL_max(m.d, 0.0f);
    b.glyph = true;
    const float k = px / mfonts[f].upem;
    if (f == F_MATH) {
        b.italic = (float)hb_ot_math_get_glyph_italics_correction(mfonts[f].font, g) * k;
        b.attach = (float)hb_ot_math_get_glyph_top_accent_attachment(mfonts[f].font, g) * k;
    } else {
        b.attach = m.w / 2;
    }
    /* Combining marks have no advance: their middle is the ink's. */
    if (m.w <= 0 && b.attach <= 0) b.attach = m.ink_x + m.ink_w / 2;
    return b;
}

/* A character: the math font, else the text font (\text{zażółć}), else the
 * plain letter of a math alphabet the font lacks. */
static Box char_box(L *l, uint32_t cp, uint32_t plain, float px)
{
    hb_codepoint_t g = 0;
    if (font_glyph(F_MATH, cp, &g)) return glyph_box(l, F_MATH, g, px);
    if (font_glyph(F_TEXT, cp, &g)) return glyph_box(l, F_TEXT, g, px);
    if (plain && plain != cp && font_glyph(F_MATH, plain, &g)) return glyph_box(l, F_MATH, g, px);
    return glyph_box(l, F_MATH, 0, px);
}

/* Upright text (function names, \text): glyphs side by side. */
static Box text_box(L *l, const char *s, size_t n, float px)
{
    Box b = empty_box(l);
    size_t i = 0;
    float x = 0;
    while (i < n) {
        const uint32_t cp = utf8_next(s, n, &i);
        if (cp == '\n' || cp == '\r' || cp == '\t') continue;
        Box c = char_box(l, cp == 0xA0 ? ' ' : cp, 0, px);
        move(l, &c, x, 0);
        x += c.w;
        b.h = SDL_max(b.h, c.h);
        b.d = SDL_max(b.d, c.d);
    }
    b.w = x;
    b.last = l->n;
    b.attach = x / 2;
    return b;
}

/* A glyph made at least `size` tall (vertical) or wide: a bigger variant
 * from the MATH table, or built from its assembly parts. */
static Box stretch_box(L *l, uint32_t cp, float size, float px, bool horizontal)
{
    hb_codepoint_t g = 0;
    if (!font_glyph(F_MATH, cp, &g)) return char_box(l, cp, 0, px);
    hb_font_t *font = mfonts[F_MATH].font;
    const float k = px / mfonts[F_MATH].upem;
    const hb_direction_t dir = horizontal ? HB_DIRECTION_LTR : HB_DIRECTION_TTB;
    const Metrics m0 = glyph_metrics(F_MATH, g, px);
    if ((horizontal ? m0.w : m0.h + m0.d) >= size) return glyph_box(l, F_MATH, g, px);

    hb_ot_math_glyph_variant_t variants[32];
    unsigned count = SDL_arraysize(variants);
    hb_ot_math_get_glyph_variants(font, g, dir, 0, &count, variants);
    hb_codepoint_t best = g;
    for (unsigned i = 0; i < count; ++i) {
        best = variants[i].glyph;
        if ((float)variants[i].advance * k >= size) return glyph_box(l, F_MATH, best, px);
    }

    hb_ot_math_glyph_part_t parts[16];
    unsigned nparts = SDL_arraysize(parts);
    hb_position_t italic = 0;
    hb_ot_math_get_glyph_assembly(font, g, dir, 0, &nparts, parts, &italic);
    if (nparts == 0) return glyph_box(l, F_MATH, best, px); /* the biggest there is */

    const float overlap = (float)hb_ot_math_get_min_connector_overlap(font, dir) * k;
    float fixed = 0, ext = 0;
    int n_fixed = 0, n_ext = 0;
    for (unsigned i = 0; i < nparts; ++i) {
        const float a = (float)parts[i].full_advance * k;
        if (parts[i].flags & HB_OT_MATH_GLYPH_PART_FLAG_EXTENDER) { ext += a; n_ext++; }
        else { fixed += a; n_fixed++; }
    }
    int reps = 0;
    float total = fixed - overlap * (float)SDL_max(n_fixed - 1, 0);
    while (total < size && n_ext > 0 && reps < 64) {
        reps++;
        const int pieces = n_fixed + reps * n_ext;
        total = fixed + ext * (float)reps - overlap * (float)(pieces - 1);
    }
    const int pieces = n_fixed + reps * n_ext;
    /* Overlap the joins a little more to land on the size exactly. */
    const float join = pieces > 1 ? overlap + SDL_max(total - size, 0.0f) / (float)(pieces - 1) : 0;

    Box b = empty_box(l);
    float pos = 0, thick = 0;
    for (unsigned i = 0; i < nparts; ++i) {
        const int times = (parts[i].flags & HB_OT_MATH_GLYPH_PART_FLAG_EXTENDER) ? reps : 1;
        for (int t = 0; t < times; ++t) {
            const Metrics pm = glyph_metrics(F_MATH, parts[i].glyph, px);
            Box pb = glyph_box(l, F_MATH, parts[i].glyph, px);
            if (horizontal) {
                move(l, &pb, pos, 0);
                b.h = SDL_max(b.h, pb.h);
                b.d = SDL_max(b.d, pb.d);
            } else {
                /* Parts go bottom to top; this one's ink bottom at pos. */
                move(l, &pb, 0, -(pos + pm.d));
                thick = SDL_max(thick, pm.w);
            }
            pos += (float)parts[i].full_advance * k - join;
        }
    }
    pos += join;
    b.last = l->n;
    if (horizontal) {
        b.w = pos;
    } else {
        b.w = thick;
        b.h = pos; /* bottom on the baseline for now */
        b.d = 0;
    }
    b.attach = b.w / 2;
    return b;
}

/* Centres a box on the math axis (delimiters, large operators). */
static void on_axis(L *l, Box *b, St st)
{
    const float axis = mc(l, st, HB_OT_MATH_CONSTANT_AXIS_HEIGHT);
    const float s = (b->h - b->d) / 2 - axis; /* down by s */
    move(l, b, 0, s);
    b->h -= s;
    b->d += s;
}

static Box delim_box(L *l, uint32_t cp, float size, St st)
{
    if (!cp) { /* \left. : the null delimiter space */
        Box b = empty_box(l);
        b.w = 0.12f * st_px(l, st);
        return b;
    }
    Box b = stretch_box(l, cp, size, st_px(l, st), false);
    on_axis(l, &b, st);
    b.glyph = false;
    return b;
}

/* The size \left / \right pick for a formula with this height / depth. */
static float delim_size(L *l, St st, float h, float d)
{
    const float axis = mc(l, st, HB_OT_MATH_CONSTANT_AXIS_HEIGHT);
    const float ext = SDL_max(h - axis, d + axis);
    return SDL_max(2 * ext * 0.901f, 2 * ext - 0.5f * st_px(l, st));
}

static Box hlist(L *l, Node *list, St st);
static Box atom(L *l, Node *nd, St st);

static const int8_t SPACING[8][8] = {
    /*            Ord Op Bin Rel Open Close Punct Inner   (negative: not in scripts) */
    /* Ord   */ { 0,  1, -2, -3,  0,   0,    0,   -1},
    /* Op    */ { 1,  1,  0, -3,  0,   0,    0,   -1},
    /* Bin   */ {-2, -2,  0,  0, -2,   0,    0,   -2},
    /* Rel   */ {-3, -3,  0,  0, -3,   0,    0,   -3},
    /* Open  */ { 0,  0,  0,  0,  0,   0,    0,    0},
    /* Close */ { 0,  1, -2, -3,  0,   0,    0,   -1},
    /* Punct */ {-1, -1,  0, -1, -1,  -1,   -1,   -1},
    /* Inner */ {-1,  1, -2, -3, -1,   0,   -1,   -1},
};

static float spacing(const L *l, int a, int b, St st)
{
    if (a >= C_NONE || b >= C_NONE) return 0;
    int v = SPACING[a][b];
    if (v < 0) {
        if (st.s >= S_S) return 0;
        v = -v;
    }
    static const float mu[4] = {0, 3, 4, 5};
    return mu[v] / 18.0f * st_px(l, st);
}

/* Bin atoms that cannot be binary (first, after an operator or a
 * relation, before a relation or a closing) become Ord (rules 5, 6). */
static void classify(Node *list)
{
    Node *prev = NULL;
    for (Node *n = list; n; n = n->next) {
        if (n->kind == NK_SPACE || n->kind == NK_STYLE) { n->eff = C_NONE; continue; }
        n->eff = n->cls;
        if (n->eff == C_BIN && (!prev || prev->eff == C_BIN || prev->eff == C_OP || prev->eff == C_REL ||
                                prev->eff == C_OPEN || prev->eff == C_PUNCT))
            n->eff = C_ORD;
        if ((n->eff == C_REL || n->eff == C_CLOSE || n->eff == C_PUNCT) && prev && prev->eff == C_BIN)
            prev->eff = C_ORD;
        prev = n;
    }
    if (prev && prev->eff == C_BIN) prev->eff = C_ORD;
}

static Box hlist(L *l, Node *list, St st)
{
    Box b = empty_box(l);
    classify(list);
    float x = 0;
    int prev = C_NONE, atoms = 0;
    Box only = b;
    for (Node *n = list; n && !l->oom; n = n->next) {
        if (n->kind == NK_STYLE) { st.s = n->style; continue; }
        if (n->kind == NK_SPACE) { x += n->amount * st_px(l, st); continue; }
        Box a = atom(l, n, st);
        if (prev != C_NONE) x += spacing(l, prev, n->eff, st);
        move(l, &a, x, 0);
        x += a.w;
        b.h = SDL_max(b.h, a.h);
        b.d = SDL_max(b.d, a.d);
        prev = n->eff;
        atoms++;
        only = a;
    }
    b.w = x;
    b.last = l->n;
    b.attach = x / 2;
    if (atoms == 1 && only.glyph && x == only.w) { /* {x}: still one character for accents */
        b.glyph = true;
        b.italic = only.italic;
        b.attach = only.attach;
    }
    return b;
}

static Box frac_box(L *l, Node *nd, St st)
{
    if (nd->style >= 0) st.s = nd->style;
    const bool D = st.s == S_D;
    const int start = l->n;
    Box num = hlist(l, nd->body, num_style(st));
    Box den = hlist(l, nd->body2, den_style(st));
    const float axis = mc(l, st, HB_OT_MATH_CONSTANT_AXIS_HEIGHT);
    const float t = nd->amount > 0 ? mc(l, st, HB_OT_MATH_CONSTANT_FRACTION_RULE_THICKNESS) : 0;
    float up, down;
    if (t > 0) {
        up = mc(l, st, D ? HB_OT_MATH_CONSTANT_FRACTION_NUMERATOR_DISPLAY_STYLE_SHIFT_UP
                         : HB_OT_MATH_CONSTANT_FRACTION_NUMERATOR_SHIFT_UP);
        down = mc(l, st, D ? HB_OT_MATH_CONSTANT_FRACTION_DENOMINATOR_DISPLAY_STYLE_SHIFT_DOWN
                           : HB_OT_MATH_CONSTANT_FRACTION_DENOMINATOR_SHIFT_DOWN);
        const float gn = mc(l, st, D ? HB_OT_MATH_CONSTANT_FRACTION_NUM_DISPLAY_STYLE_GAP_MIN
                                     : HB_OT_MATH_CONSTANT_FRACTION_NUMERATOR_GAP_MIN);
        const float gd = mc(l, st, D ? HB_OT_MATH_CONSTANT_FRACTION_DENOM_DISPLAY_STYLE_GAP_MIN
                                     : HB_OT_MATH_CONSTANT_FRACTION_DENOMINATOR_GAP_MIN);
        up = SDL_max(up, axis + t / 2 + gn + num.d);
        down = SDL_max(down, den.h + gd + t / 2 - axis);
    } else {
        up = mc(l, st, D ? HB_OT_MATH_CONSTANT_STACK_TOP_DISPLAY_STYLE_SHIFT_UP : HB_OT_MATH_CONSTANT_STACK_TOP_SHIFT_UP);
        down = mc(l, st, D ? HB_OT_MATH_CONSTANT_STACK_BOTTOM_DISPLAY_STYLE_SHIFT_DOWN
                           : HB_OT_MATH_CONSTANT_STACK_BOTTOM_SHIFT_DOWN);
        const float gap = mc(l, st, D ? HB_OT_MATH_CONSTANT_STACK_DISPLAY_STYLE_GAP_MIN : HB_OT_MATH_CONSTANT_STACK_GAP_MIN);
        const float clear = (up - num.d) - (den.h - down);
        if (clear < gap) { up += (gap - clear) / 2; down += (gap - clear) / 2; }
    }
    const float pad = (nd->cp || nd->cp2) ? 0 : 0.12f * st_px(l, st);
    const float inner = SDL_max(num.w, den.w);
    move(l, &num, pad + (inner - num.w) / 2, -up);
    move(l, &den, pad + (inner - den.w) / 2, down);
    if (t > 0) rect(l, pad, -(axis + t / 2), inner, t);
    Box b = empty_box(l);
    b.first = start;
    b.last = l->n;
    b.w = inner + 2 * pad;
    b.h = up + num.h;
    b.d = down + den.d;
    b.attach = b.w / 2;
    if (nd->cp || nd->cp2) { /* \binom: ( ) around */
        const float size = delim_size(l, st, b.h, b.d);
        Box lb = delim_box(l, nd->cp, size, st);
        move(l, &b, lb.w, 0);
        Box rb = delim_box(l, nd->cp2, size, st);
        move(l, &rb, lb.w + b.w, 0);
        b.w += lb.w + rb.w;
        b.h = SDL_max(b.h, SDL_max(lb.h, rb.h));
        b.d = SDL_max(b.d, SDL_max(lb.d, rb.d));
        b.first = start;
        b.last = l->n;
    }
    return b;
}

static Box sqrt_box(L *l, Node *nd, St st)
{
    const int start = l->n;
    const bool D = st.s == S_D;
    Box body = hlist(l, nd->body, cramp(st));
    const float t = mc(l, st, HB_OT_MATH_CONSTANT_RADICAL_RULE_THICKNESS);
    float gap = mc(l, st, D ? HB_OT_MATH_CONSTANT_RADICAL_DISPLAY_STYLE_VERTICAL_GAP
                            : HB_OT_MATH_CONSTANT_RADICAL_VERTICAL_GAP);
    const float extra = mc(l, st, HB_OT_MATH_CONSTANT_RADICAL_EXTRA_ASCENDER);
    const float need = body.h + body.d + gap + t;
    Box rad = stretch_box(l, 0x221A, need, st_px(l, st), false);
    const float rad_total = rad.h + rad.d;
    if (rad_total > need) gap += (rad_total - need) / 2;
    const float top = body.h + gap + t; /* the bar's top, above the baseline */
    const float raise = top - rad.h;
    move(l, &rad, 0, -raise);
    rad.h += raise;
    rad.d -= raise;

    float x = 0;
    if (nd->body2) { /* \sqrt[n]: the index sits on the radical's left arm */
        St ist = {S_SS, false};
        Box idx = hlist(l, nd->body2, ist);
        const float before = mc(l, st, HB_OT_MATH_CONSTANT_RADICAL_KERN_BEFORE_DEGREE);
        const float after = mc(l, st, HB_OT_MATH_CONSTANT_RADICAL_KERN_AFTER_DEGREE);
        const float pct = (float)hb_ot_math_get_constant(mfonts[F_MATH].font,
                                                         HB_OT_MATH_CONSTANT_RADICAL_DEGREE_BOTTOM_RAISE_PERCENT) / 100.0f;
        const float base = -rad.d + pct * (rad.h + rad.d); /* index baseline above ours */
        move(l, &idx, before, -base);
        x = SDL_max(before + idx.w + after, 0.0f);
        body.h = SDL_max(body.h, base + idx.h);
    }
    move(l, &rad, x, 0);
    move(l, &body, x + rad.w, 0);
    rect(l, x + rad.w, -top, body.w, t);
    Box b = empty_box(l);
    b.first = start;
    b.last = l->n;
    b.w = x + rad.w + body.w;
    b.h = SDL_max(top + extra, body.h);
    b.d = SDL_max(body.d, rad.d);
    b.attach = b.w / 2;
    return b;
}

static Box accent_box(L *l, Node *nd, St st)
{
    const int start = l->n;
    Box base = hlist(l, nd->body, cramp(st));
    const float px = st_px(l, st);
    Box acc = (nd->flags & NF_WIDE) ? stretch_box(l, nd->cp, base.w, px, true) : char_box(l, nd->cp, 0, px);
    const float base_at = base.glyph ? base.attach : base.w / 2;
    const float acc_at = (nd->flags & NF_WIDE) ? acc.w / 2 : acc.attach;
    const float raise = SDL_max(0.0f, base.h - mc(l, st, HB_OT_MATH_CONSTANT_ACCENT_BASE_HEIGHT));
    move(l, &acc, base_at - acc_at, -raise);
    Box b = base;
    b.first = start;
    b.last = l->n;
    b.h = SDL_max(base.h, acc.h + raise);
    b.glyph = false;
    return b;
}

static Box bar_box(L *l, Node *nd, St st, bool over)
{
    const int start = l->n;
    Box body = hlist(l, nd->body, over ? cramp(st) : st);
    Box b = body;
    b.first = start;
    b.glyph = false;
    if (over) {
        const float t = mc(l, st, HB_OT_MATH_CONSTANT_OVERBAR_RULE_THICKNESS);
        const float gap = mc(l, st, HB_OT_MATH_CONSTANT_OVERBAR_VERTICAL_GAP);
        const float extra = mc(l, st, HB_OT_MATH_CONSTANT_OVERBAR_EXTRA_ASCENDER);
        rect(l, 0, -(body.h + gap + t), body.w, t);
        b.h = body.h + gap + t + extra;
    } else {
        const float t = mc(l, st, HB_OT_MATH_CONSTANT_UNDERBAR_RULE_THICKNESS);
        const float gap = mc(l, st, HB_OT_MATH_CONSTANT_UNDERBAR_VERTICAL_GAP);
        const float extra = mc(l, st, HB_OT_MATH_CONSTANT_UNDERBAR_EXTRA_DESCENDER);
        rect(l, 0, body.d + gap, body.w, t);
        b.d = body.d + gap + t + extra;
    }
    b.last = l->n;
    return b;
}

/* The ink's real top / bottom (boxes clamp them at the baseline): an
 * arrow drawn on the axis has its bottom above the baseline. */
static void ink_extent(const L *l, const Box *b, float *top, float *bottom)
{
    float t = 1e9f, bo = -1e9f;
    for (int i = b->first; i < b->last; ++i) {
        const Item *it = &l->items[i];
        if (it->rect) {
            t = SDL_min(t, it->y);
            bo = SDL_max(bo, it->y + it->h);
            continue;
        }
        const Metrics m = glyph_metrics(it->font, it->glyph, it->px);
        t = SDL_min(t, it->y - m.h);
        bo = SDL_max(bo, it->y + m.d);
    }
    if (t > bo) t = bo = 0;
    *top = -t;     /* above the baseline */
    *bottom = bo;  /* below it */
}

static Box brace_box(L *l, Node *nd, St st)
{
    const int start = l->n;
    const bool under = (nd->flags & NF_UNDER) != 0;
    Box body = hlist(l, nd->body, st);
    Box br = stretch_box(l, nd->cp, body.w, st_px(l, st), true);
    const float gap = 0.1f * st_px(l, st);
    const float x = (body.w - br.w) / 2;
    Box b = body;
    b.first = start;
    b.glyph = false;
    float top, bottom;
    ink_extent(l, &br, &top, &bottom);
    if (under) {
        move(l, &br, x, body.d + gap + top);
        b.d = body.d + gap + top + bottom;
    } else {
        move(l, &br, x, -(body.h + gap + bottom));
        b.h = body.h + gap + bottom + top;
    }
    b.w = SDL_max(body.w, br.w);
    b.last = l->n;
    return b;
}

static Box leftright_box(L *l, Node *nd, St st)
{
    const int start = l->n;
    /* Lay out the pieces between \middle's first, for the size. */
    enum { MAX_SEG = 16 };
    Box seg[MAX_SEG];
    uint32_t mid[MAX_SEG];
    int nseg = 0;
    Node *n = nd->body;
    float h = 0, d = 0;
    while (nseg < MAX_SEG) {
        Node *first = n, *prev = NULL;
        while (n && n->kind != NK_MIDDLE) { prev = n; n = n->next; }
        if (prev) prev->next = NULL;
        seg[nseg] = hlist(l, prev ? first : NULL, st);
        if (prev) prev->next = n;
        h = SDL_max(h, seg[nseg].h);
        d = SDL_max(d, seg[nseg].d);
        mid[nseg] = n ? n->cp : 0;
        nseg++;
        if (!n) break;
        n = n->next;
    }
    const float size = delim_size(l, st, h, d);
    Box b = empty_box(l);
    b.first = start;
    float x = 0;
    Box lb = delim_box(l, nd->cp, size, st);
    x += lb.w;
    b.h = SDL_max(h, lb.h);
    b.d = SDL_max(d, lb.d);
    for (int i = 0; i < nseg; ++i) {
        move(l, &seg[i], x, 0);
        x += seg[i].w;
        if (i + 1 < nseg) {
            const float sp = spacing(l, C_REL, C_ORD, st);
            Box mb = delim_box(l, mid[i], size, st);
            move(l, &mb, x + sp, 0);
            x += mb.w + 2 * sp;
            b.h = SDL_max(b.h, mb.h);
            b.d = SDL_max(b.d, mb.d);
        }
    }
    Box rb = delim_box(l, nd->cp2, size, st);
    move(l, &rb, x, 0);
    x += rb.w;
    b.h = SDL_max(b.h, rb.h);
    b.d = SDL_max(b.d, rb.d);
    b.w = x;
    b.last = l->n;
    b.attach = x / 2;
    return b;
}

static Box array_box(L *l, Node *nd, St st)
{
    const int start = l->n;
    St cst = st;
    if (nd->style >= 0) cst.s = st.s >= S_S ? SDL_max(st.s, (int)nd->style) : nd->style;
    cst.cramped = false;
    int rows = 0, cols = 0, c = 0;
    for (Node *n = nd->body; n; n = n->next) {
        c++;
        if ((n->flags & NF_ROWEND) || !n->next) { rows++; cols = SDL_max(cols, c); c = 0; }
    }
    Box b = empty_box(l);
    if (rows == 0 || cols == 0) return b;
    Box *cells = (Box *)SDL_calloc((size_t)rows * (size_t)cols, sizeof(Box));
    float *colw = (float *)SDL_calloc((size_t)cols, sizeof(float));
    float *rowh = (float *)SDL_calloc((size_t)rows * 2, sizeof(float));
    if (!cells || !colw || !rowh) {
        SDL_free(cells); SDL_free(colw); SDL_free(rowh);
        l->oom = true;
        return b;
    }
    const float em = st_px(l, cst);
    const bool small = (nd->flags & NF_SMALL) != 0;
    const float skip = (small ? 1.0f : 1.2f) * em;
    int r = 0;
    c = 0;
    for (Node *n = nd->body; n; n = n->next) {
        /* Aligned "a &= b": the right half starts as if after an atom,
         * so "=" keeps its spaces (amsmath puts {} there). */
        Node lead;
        SDL_zero(lead);
        lead.kind = NK_GROUP;
        lead.cls = C_ORD;
        lead.style = -1;
        lead.next = n->body;
        const bool pad_left = (nd->flags & NF_ALIGN) && (c % 2) == 1 && n->body;
        Box cb = hlist(l, pad_left ? &lead : n->body, cst);
        cells[r * cols + c] = cb;
        colw[c] = SDL_max(colw[c], cb.w);
        rowh[2 * r] = SDL_max(rowh[2 * r], SDL_max(cb.h, 0.7f * skip));
        rowh[2 * r + 1] = SDL_max(rowh[2 * r + 1], SDL_max(cb.d, 0.3f * skip));
        c++;
        if ((n->flags & NF_ROWEND) || !n->next) { r++; c = 0; }
        if (r >= rows) break;
    }
    const float jot = (nd->flags & NF_ALIGN) ? 0.25f * em : small ? 0.1f * em : 0.0f;
    float total = 0;
    for (r = 0; r < rows; ++r) total += rowh[2 * r] + rowh[2 * r + 1] + (r ? jot : 0);
    const bool aligned = (nd->flags & NF_ALIGN) != 0;
    const float axis = mc(l, st, HB_OT_MATH_CONSTANT_AXIS_HEIGHT);
    const float top = total / 2 + axis; /* height above our baseline */
    const size_t speclen = nd->str ? SDL_strlen(nd->str) : 0;
    float y = -top;
    for (r = 0; r < rows; ++r) {
        if (r) y += jot;
        const float base = y + rowh[2 * r];
        float x = 0;
        for (c = 0; c < cols; ++c) {
            char al = speclen ? nd->str[c < (int)speclen ? c : (aligned ? c % (int)speclen : (int)speclen - 1)] : 'c';
            Box *cb = &cells[r * cols + c];
            const float off = al == 'l' ? 0 : al == 'r' ? colw[c] - cb->w : (colw[c] - cb->w) / 2;
            move(l, cb, x + off, base);
            x += colw[c];
            if (c + 1 < cols) {
                /* Aligned: "r=l" pairs touch; a gap between pairs. */
                if (aligned && speclen >= 2) x += (c % 2 == 0) ? 0 : 1.0f * em;
                else x += nd->amount * em;
            }
        }
        b.w = SDL_max(b.w, x);
        y = base + rowh[2 * r + 1];
    }
    b.h = top;
    b.d = total - top;
    b.first = start;
    b.last = l->n;
    SDL_free(cells);
    SDL_free(colw);
    SDL_free(rowh);
    if (nd->cp || nd->cp2) {
        const float size = SDL_max(delim_size(l, st, b.h, b.d), b.h + b.d);
        Box inner = b;
        Box lb = delim_box(l, nd->cp, size, st);
        const float pad = nd->cp ? 0.1f * em : 0;
        move(l, &inner, lb.w + pad, 0);
        Box rb = delim_box(l, nd->cp2, size, st);
        move(l, &rb, lb.w + pad + inner.w + (nd->cp2 ? 0.1f * em : 0), 0);
        b.w = lb.w + pad + inner.w + (nd->cp2 ? 0.1f * em : 0) + rb.w;
        b.h = SDL_max(b.h, SDL_max(lb.h, rb.h));
        b.d = SDL_max(b.d, SDL_max(lb.d, rb.d));
        b.first = start;
        b.last = l->n;
    }
    b.attach = b.w / 2;
    return b;
}

static Box large_op(L *l, Node *nd, St st)
{
    hb_codepoint_t g = 0;
    const float px = st_px(l, st);
    if (!font_glyph(F_MATH, nd->cp, &g)) return char_box(l, nd->cp, 0, px);
    if (st.s == S_D) {
        const float min = mc(l, st, HB_OT_MATH_CONSTANT_DISPLAY_OPERATOR_MIN_HEIGHT);
        const float k = px / mfonts[F_MATH].upem;
        hb_ot_math_glyph_variant_t variants[16];
        unsigned count = SDL_arraysize(variants);
        hb_ot_math_get_glyph_variants(mfonts[F_MATH].font, g, HB_DIRECTION_TTB, 0, &count, variants);
        for (unsigned i = 0; i < count; ++i) {
            g = variants[i].glyph;
            if ((float)variants[i].advance * k >= min) break;
        }
    }
    Box b = glyph_box(l, F_MATH, g, px);
    on_axis(l, &b, st);
    return b;
}

static Box nucleus(L *l, Node *nd, St st)
{
    const float px = st_px(l, st);
    switch (nd->kind) {
    case NK_CHAR:
        if (nd->flags & NF_LARGE) return large_op(l, nd, st);
        return char_box(l, nd->cp, nd->cp2, px);
    case NK_RUN:
    case NK_TEXT: return text_box(l, nd->str, nd->len, px);
    case NK_GROUP: return hlist(l, nd->body, st);
    case NK_FRAC: return frac_box(l, nd, st);
    case NK_SQRT: return sqrt_box(l, nd, st);
    case NK_ACCENT: return accent_box(l, nd, st);
    case NK_OVERLINE: return bar_box(l, nd, st, true);
    case NK_UNDERLINE: return bar_box(l, nd, st, false);
    case NK_BRACE: return brace_box(l, nd, st);
    case NK_LEFTRIGHT: return leftright_box(l, nd, st);
    case NK_MIDDLE: return delim_box(l, nd->cp, 1.2f * px, st);
    case NK_BIGDELIM: return delim_box(l, nd->cp, nd->amount * px, st);
    case NK_ARRAY: return array_box(l, nd, st);
    case NK_BOXED: {
        const int start = l->n;
        Box body = hlist(l, nd->body, st);
        const float pad = 0.3f * px, t = SDL_max(mc(l, st, HB_OT_MATH_CONSTANT_FRACTION_RULE_THICKNESS), 1.0f);
        move(l, &body, pad + t, 0);
        const float w = body.w + 2 * (pad + t), top = body.h + pad + t, bot = body.d + pad + t;
        rect(l, 0, -top, w, t);
        rect(l, 0, bot - t, w, t);
        rect(l, 0, -top, t, top + bot);
        rect(l, w - t, -top, t, top + bot);
        Box b = empty_box(l);
        b.first = start;
        b.last = l->n;
        b.w = w;
        b.h = top;
        b.d = bot;
        b.attach = w / 2;
        return b;
    }
    case NK_PHANTOM: {
        Box b = hlist(l, nd->body, st);
        l->n = b.first; /* sizes only: its items were the last ones */
        b.last = b.first;
        if (nd->flags & NF_HPHANTOM) b.h = b.d = 0;
        if (nd->flags & NF_VPHANTOM) b.w = 0;
        b.glyph = false;
        return b;
    }
    case NK_NOT: {
        const int start = l->n;
        Box base = nd->body ? atom(l, nd->body, st) : empty_box(l);
        Box slash = char_box(l, '/', 0, px);
        move(l, &slash, (base.w - slash.w) / 2, 0);
        Box b = base;
        b.first = start;
        b.last = l->n;
        b.glyph = false;
        return b;
    }
    default: return empty_box(l);
    }
}

/* Superscript and subscript beside the nucleus (rule 18). */
static bool is_prime(const Node *n)
{
    return n && n->kind == NK_CHAR && n->cp >= 0x2032 && n->cp <= 0x2034 && !n->sup && !n->sub;
}

static Box scripts_box(L *l, Node *nd, Box nuc, St st)
{
    const int start = nuc.first;
    const bool large = nd->kind == NK_CHAR && (nd->flags & NF_LARGE);
    const bool ch = nuc.glyph && !large;
    const float italic = (ch || large) ? nuc.italic : 0;
    /* Primes (f', f'') are drawn at full size: the font raises the glyph
     * itself. Whatever follows them (f'^2) is the real superscript. */
    Node *sup_list = nd->sup;
    float primes = 0;
    if (is_prime(sup_list)) {
        float x = nuc.w + italic;
        while (is_prime(sup_list)) {
            Box pb = char_box(l, sup_list->cp, 0, st_px(l, st));
            move(l, &pb, x, 0);
            x += pb.w;
            nuc.h = SDL_max(nuc.h, pb.h);
            sup_list = sup_list->next;
        }
        primes = x - nuc.w;
        nuc.w = x;
        nuc.last = l->n;
    }
    Box sup = empty_box(l), sub = empty_box(l);
    float up = 0, down = 0;
    if (sup_list) {
        sup = hlist(l, sup_list, sup_style(st));
        up = SDL_max(mc(l, st, st.cramped ? HB_OT_MATH_CONSTANT_SUPERSCRIPT_SHIFT_UP_CRAMPED
                                           : HB_OT_MATH_CONSTANT_SUPERSCRIPT_SHIFT_UP),
                     sup.d + mc(l, st, HB_OT_MATH_CONSTANT_SUPERSCRIPT_BOTTOM_MIN));
        if (!ch) up = SDL_max(up, nuc.h - mc(l, st, HB_OT_MATH_CONSTANT_SUPERSCRIPT_BASELINE_DROP_MAX));
    }
    if (nd->sub) {
        sub = hlist(l, nd->sub, sub_style(st));
        down = SDL_max(mc(l, st, HB_OT_MATH_CONSTANT_SUBSCRIPT_SHIFT_DOWN),
                       sub.h - mc(l, st, HB_OT_MATH_CONSTANT_SUBSCRIPT_TOP_MAX));
        if (!ch) down = SDL_max(down, nuc.d + mc(l, st, HB_OT_MATH_CONSTANT_SUBSCRIPT_BASELINE_DROP_MIN));
    }
    if (sup_list && nd->sub) {
        const float gap_min = mc(l, st, HB_OT_MATH_CONSTANT_SUB_SUPERSCRIPT_GAP_MIN);
        const float gap = (up - sup.d) - (sub.h - down);
        if (gap < gap_min) {
            down += gap_min - gap;
            const float lift = mc(l, st, HB_OT_MATH_CONSTANT_SUPERSCRIPT_BOTTOM_MAX_WITH_SUBSCRIPT) - (up - sup.d);
            if (lift > 0) { up += lift; down -= lift; }
        }
    }
    const float sup_x = nuc.w + (large || primes > 0 ? 0 : italic);
    const float sub_x = nuc.w - primes - (large ? italic : 0);
    move(l, &sup, sup_x, -up);
    move(l, &sub, sub_x, down);
    const bool scripts = sup_list || nd->sub;
    const float after = scripts ? mc(l, st, HB_OT_MATH_CONSTANT_SPACE_AFTER_SCRIPT) : 0;
    Box b = nuc;
    b.first = start;
    b.last = l->n;
    b.w = SDL_max(nuc.w, SDL_max(sup_list ? sup_x + sup.w : 0, nd->sub ? sub_x + sub.w : 0)) + after;
    if (sup_list) b.h = SDL_max(b.h, up + sup.h);
    if (nd->sub) b.d = SDL_max(b.d, down + sub.d);
    b.glyph = false;
    return b;
}

/* Limits centred above and below (rule 13a). */
static Box limits_box(L *l, Node *nd, Box nuc, St st)
{
    const int start = nuc.first;
    Box over = nd->sup ? hlist(l, nd->sup, sup_style(st)) : empty_box(l);
    Box under = nd->sub ? hlist(l, nd->sub, sub_style(st)) : empty_box(l);
    const float w = SDL_max(nuc.w, SDL_max(over.w, under.w));
    const float italic = (nd->flags & NF_LARGE) ? nuc.italic : 0;
    move(l, &nuc, (w - nuc.w) / 2, 0);
    Box b = nuc;
    b.first = start;
    b.w = w;
    b.glyph = false;
    if (nd->sup) {
        const float up = nuc.h + SDL_max(mc(l, st, HB_OT_MATH_CONSTANT_UPPER_LIMIT_GAP_MIN) + over.d,
                                         mc(l, st, HB_OT_MATH_CONSTANT_UPPER_LIMIT_BASELINE_RISE_MIN));
        move(l, &over, (w - over.w) / 2 + italic / 2, -up);
        b.h = up + over.h;
    }
    if (nd->sub) {
        const float down = nuc.d + SDL_max(mc(l, st, HB_OT_MATH_CONSTANT_LOWER_LIMIT_GAP_MIN) + under.h,
                                           mc(l, st, HB_OT_MATH_CONSTANT_LOWER_LIMIT_BASELINE_DROP_MIN));
        move(l, &under, (w - under.w) / 2 - italic / 2, down);
        b.d = down + under.d;
    }
    b.last = l->n;
    return b;
}

static Box atom(L *l, Node *nd, St st)
{
    Box nuc = nucleus(l, nd, st);
    if (!nd->sub && !nd->sup) return nuc;
    const bool limits = nd->limits == 1 || (nd->limits == 0 && (nd->flags & NF_LIMITS) && st.s == S_D);
    return limits ? limits_box(l, nd, nuc, st) : scripts_box(l, nd, nuc, st);
}

/* --------------------------------------------------------------- API -- */

MathBox *math_layout(const char *src, size_t n, bool display, float px)
{
    if (!font_open(F_MATH) || px <= 0) return NULL;
    P p;
    SDL_zero(p);
    p.s = src;
    p.n = n;
    Node *root = parse_formula(&p, display);
    L l;
    SDL_zero(l);
    l.px = SDL_roundf(px * 4) / 4;
    l.script_pct = (float)hb_ot_math_get_constant(mfonts[F_MATH].font, HB_OT_MATH_CONSTANT_SCRIPT_PERCENT_SCALE_DOWN) / 100.0f;
    l.sscript_pct = (float)hb_ot_math_get_constant(mfonts[F_MATH].font, HB_OT_MATH_CONSTANT_SCRIPT_SCRIPT_PERCENT_SCALE_DOWN) / 100.0f;
    if (l.script_pct <= 0) l.script_pct = 0.7f;
    if (l.sscript_pct <= 0) l.sscript_pct = 0.5f;
    St st = {display ? S_D : S_T, false};
    Box b = p.oom ? empty_box(&l) : hlist(&l, root, st);
    free_chunks(&p);
    if (l.oom) { SDL_free(l.items); return NULL; }
    MathBox *box = (MathBox *)SDL_malloc(sizeof(MathBox) + (size_t)l.n * sizeof(Item));
    if (box) {
        box->w = b.w;
        box->h = b.h;
        box->d = b.d;
        box->count = l.n;
        if (l.n) SDL_memcpy(box->items, l.items, (size_t)l.n * sizeof(Item));
    }
    SDL_free(l.items);
    return box;
}

void math_box_size(const MathBox *box, float *w, float *ascent, float *descent)
{
    if (w) *w = box ? box->w : 0;
    if (ascent) *ascent = box ? box->h : 0;
    if (descent) *descent = box ? box->d : 0;
}

void math_draw(const MathBox *box, TTF_TextEngine *engine, SDL_Renderer *renderer,
               float x, float baseline, SDL_Color color)
{
    if (!box || box->count == 0) return;
    static MdvGlyph *glyphs;
    static int cap;
    if (box->count > cap) {
        MdvGlyph *g = (MdvGlyph *)SDL_realloc(glyphs, (size_t)box->count * sizeof(MdvGlyph));
        if (!g) return;
        glyphs = g;
        cap = box->count;
    }
    int n = 0;
    bool rects = false;
    for (int i = 0; i < box->count; ++i) {
        const Item *it = &box->items[i];
        if (it->rect) { rects = true; continue; }
        glyphs[n].font = it->gf;
        glyphs[n].index = it->glyph;
        glyphs[n].x = x + it->x;
        glyphs[n].y = baseline + it->y;
        n++;
    }
    mdv_text_draw_glyphs(engine, glyphs, n, color);
    if (!rects) return;
    Uint8 r0, g0, b0, a0;
    SDL_BlendMode mode;
    SDL_GetRenderDrawColor(renderer, &r0, &g0, &b0, &a0);
    SDL_GetRenderDrawBlendMode(renderer, &mode);
    SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < box->count; ++i) {
        const Item *it = &box->items[i];
        if (!it->rect) continue;
        /* Whole pixels, at least one tall: crisp rules. */
        const float x0 = SDL_roundf(x + it->x), x1 = SDL_roundf(x + it->x + it->w);
        const float y0 = SDL_roundf(baseline + it->y);
        const float h = SDL_max(1.0f, SDL_roundf(it->h));
        const SDL_FRect rc = {x0, y0, SDL_max(1.0f, x1 - x0), h};
        SDL_RenderFillRect(renderer, &rc);
    }
    SDL_SetRenderDrawColor(renderer, r0, g0, b0, a0);
    SDL_SetRenderDrawBlendMode(renderer, mode);
}

void math_free(MathBox *box) { SDL_free(box); }

bool math_inline_ok(const char *src, size_t n, size_t delim, char next)
{
    if (n <= 2 * delim) return false;
    const char first = src[delim], last = src[n - delim - 1];
    if (first == ' ' || first == '\t' || first == '\n' || first == '\r') return false;
    if (last == ' ' || last == '\t' || last == '\n' || last == '\r') return false;
    if (delim == 1 && next >= '0' && next <= '9') return false;
    return true;
}

/*
 * LaTeX math as styled Unicode text (see math.h).
 */
#include "math.h"
#include "document.h"

#include <SDL3/SDL.h>

/* ------------------------------------------------------------ output -- */

typedef struct Run { uint32_t start, len; uint16_t style; } Run;

/* Text collected as runs, so a fraction's parts can be looked at before
 * they are emitted (to decide whether they need parentheses). */
typedef struct Out {
    char *buf;
    size_t len, cap;
    Run *runs;
    uint32_t count, cap_runs;
} Out;

static void out_text(Out *o, const char *s, size_t n, uint16_t style)
{
    if (n == 0) return;
    if (o->len + n > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 128;
        while (cap < o->len + n) cap *= 2;
        char *b = SDL_realloc(o->buf, cap);
        if (!b) return;
        o->buf = b;
        o->cap = cap;
    }
    SDL_memcpy(o->buf + o->len, s, n);
    if (o->count && o->runs[o->count - 1].style == style &&
        o->runs[o->count - 1].start + o->runs[o->count - 1].len == o->len) {
        o->runs[o->count - 1].len += (uint32_t)n;
    } else {
        if (o->count == o->cap_runs) {
            uint32_t cap = o->cap_runs ? o->cap_runs * 2 : 16;
            Run *r = SDL_realloc(o->runs, sizeof(Run) * cap);
            if (!r) return;
            o->runs = r;
            o->cap_runs = cap;
        }
        o->runs[o->count++] = (Run){(uint32_t)o->len, (uint32_t)n, style};
    }
    o->len += n;
}

static void out_str(Out *o, const char *s, uint16_t style) { out_text(o, s, SDL_strlen(s), style); }

static void out_cp(Out *o, uint32_t cp, uint16_t style)
{
    char b[4];
    char *e = SDL_UCS4ToUTF8(cp, b);
    out_text(o, b, (size_t)(e - b), style);
}

static void out_append(Out *o, const Out *from)
{
    for (uint32_t i = 0; i < from->count; ++i)
        out_text(o, from->buf + from->runs[i].start, from->runs[i].len, from->runs[i].style);
}

static void out_free(Out *o)
{
    SDL_free(o->buf);
    SDL_free(o->runs);
    SDL_zerop(o);
}

static bool out_ends_with_space(const Out *o) { return o->len == 0 || o->buf[o->len - 1] == ' ' || o->buf[o->len - 1] == '\n'; }

/* ------------------------------------------------------------ tables -- */

enum { K_ORD, K_OP, K_REL, K_BIG, K_FUNC, K_OPEN, K_CLOSE, K_PUNCT };

typedef struct Sym { const char *name; const char *text; uint8_t kind; } Sym;

/* Sorted by name (byte order) for the binary search. */
static const Sym SYMS[] = {
    {"Delta", "\xCE\x94", K_ORD}, {"Downarrow", "\xE2\x87\x93", K_REL}, {"Gamma", "\xCE\x93", K_ORD},
    {"Im", "\xE2\x84\x91", K_ORD}, {"Lambda", "\xCE\x9B", K_ORD}, {"Leftarrow", "\xE2\x87\x90", K_REL},
    {"Leftrightarrow", "\xE2\x87\x94", K_REL}, {"Longleftarrow", "\xE2\x9F\xB8", K_REL},
    {"Longleftrightarrow", "\xE2\x9F\xBA", K_REL}, {"Longrightarrow", "\xE2\x9F\xB9", K_REL},
    {"Omega", "\xCE\xA9", K_ORD}, {"Phi", "\xCE\xA6", K_ORD}, {"Pi", "\xCE\xA0", K_ORD},
    {"Psi", "\xCE\xA8", K_ORD}, {"Re", "\xE2\x84\x9C", K_ORD}, {"Rightarrow", "\xE2\x87\x92", K_REL},
    {"Sigma", "\xCE\xA3", K_ORD}, {"Theta", "\xCE\x98", K_ORD}, {"Uparrow", "\xE2\x87\x91", K_REL},
    {"Upsilon", "\xCE\xA5", K_ORD}, {"Xi", "\xCE\x9E", K_ORD},
    {"aleph", "\xE2\x84\xB5", K_ORD}, {"alpha", "\xCE\xB1", K_ORD}, {"amalg", "\xE2\xA8\xBF", K_OP},
    {"angle", "\xE2\x88\xA0", K_ORD}, {"approx", "\xE2\x89\x88", K_REL}, {"arccos", "arccos", K_FUNC},
    {"arcsin", "arcsin", K_FUNC}, {"arctan", "arctan", K_FUNC}, {"arg", "arg", K_FUNC},
    {"ast", "\xE2\x88\x97", K_OP}, {"backslash", "\\", K_ORD}, {"beta", "\xCE\xB2", K_ORD},
    {"bigcap", "\xE2\x8B\x82", K_BIG}, {"bigcup", "\xE2\x8B\x83", K_BIG}, {"bigoplus", "\xE2\xA8\x81", K_BIG},
    {"bigotimes", "\xE2\xA8\x82", K_BIG}, {"bigvee", "\xE2\x8B\x81", K_BIG}, {"bigwedge", "\xE2\x8B\x80", K_BIG},
    {"bot", "\xE2\x8A\xA5", K_ORD}, {"bullet", "\xE2\x88\x99", K_OP}, {"cap", "\xE2\x88\xA9", K_OP},
    {"cdot", "\xC2\xB7", K_OP}, {"cdots", "\xE2\x8B\xAF", K_ORD}, {"checkmark", "\xE2\x9C\x93", K_ORD},
    {"chi", "\xCF\x87", K_ORD}, {"circ", "\xE2\x88\x98", K_OP}, {"cong", "\xE2\x89\x85", K_REL},
    {"cos", "cos", K_FUNC}, {"cosh", "cosh", K_FUNC}, {"cot", "cot", K_FUNC}, {"csc", "csc", K_FUNC},
    {"cup", "\xE2\x88\xAA", K_OP}, {"dagger", "\xE2\x80\xA0", K_OP}, {"ddots", "\xE2\x8B\xB1", K_ORD},
    {"deg", "deg", K_FUNC}, {"degree", "\xC2\xB0", K_ORD}, {"delta", "\xCE\xB4", K_ORD},
    {"det", "det", K_FUNC}, {"dim", "dim", K_FUNC}, {"div", "\xC3\xB7", K_OP},
    {"dots", "\xE2\x80\xA6", K_ORD}, {"downarrow", "\xE2\x86\x93", K_REL}, {"ell", "\xE2\x84\x93", K_ORD},
    {"emptyset", "\xE2\x88\x85", K_ORD}, {"epsilon", "\xCF\xB5", K_ORD}, {"equiv", "\xE2\x89\xA1", K_REL},
    {"eta", "\xCE\xB7", K_ORD}, {"exists", "\xE2\x88\x83", K_ORD}, {"exp", "exp", K_FUNC},
    {"forall", "\xE2\x88\x80", K_ORD}, {"gamma", "\xCE\xB3", K_ORD}, {"gcd", "gcd", K_FUNC},
    {"ge", "\xE2\x89\xA5", K_REL}, {"geq", "\xE2\x89\xA5", K_REL}, {"geqslant", "\xE2\xA9\xBE", K_REL},
    {"gets", "\xE2\x86\x90", K_REL}, {"gg", "\xE2\x89\xAB", K_REL}, {"hbar", "\xE2\x84\x8F", K_ORD},
    {"iff", "\xE2\x9F\xBA", K_REL}, {"iiint", "\xE2\x88\xAD", K_BIG}, {"iint", "\xE2\x88\xAC", K_BIG},
    {"implies", "\xE2\x9F\xB9", K_REL}, {"in", "\xE2\x88\x88", K_REL}, {"inf", "inf", K_FUNC},
    {"infty", "\xE2\x88\x9E", K_ORD}, {"int", "\xE2\x88\xAB", K_BIG}, {"iota", "\xCE\xB9", K_ORD},
    {"kappa", "\xCE\xBA", K_ORD}, {"ker", "ker", K_FUNC}, {"lambda", "\xCE\xBB", K_ORD},
    {"land", "\xE2\x88\xA7", K_OP}, {"langle", "\xE2\x9F\xA8", K_OPEN}, {"lbrace", "{", K_OPEN},
    {"lceil", "\xE2\x8C\x88", K_OPEN}, {"ldots", "\xE2\x80\xA6", K_ORD}, {"le", "\xE2\x89\xA4", K_REL},
    {"leftarrow", "\xE2\x86\x90", K_REL}, {"leftrightarrow", "\xE2\x86\x94", K_REL},
    {"leq", "\xE2\x89\xA4", K_REL}, {"leqslant", "\xE2\xA9\xBD", K_REL}, {"lfloor", "\xE2\x8C\x8A", K_OPEN},
    {"lg", "lg", K_FUNC}, {"lim", "lim", K_FUNC}, {"liminf", "lim inf", K_FUNC},
    {"limsup", "lim sup", K_FUNC}, {"ll", "\xE2\x89\xAA", K_REL}, {"ln", "ln", K_FUNC},
    {"lnot", "\xC2\xAC", K_ORD}, {"log", "log", K_FUNC}, {"longleftarrow", "\xE2\x9F\xB5", K_REL},
    {"longmapsto", "\xE2\x9F\xBC", K_REL}, {"longrightarrow", "\xE2\x9F\xB6", K_REL},
    {"lor", "\xE2\x88\xA8", K_OP}, {"mapsto", "\xE2\x86\xA6", K_REL}, {"max", "max", K_FUNC},
    {"mid", "\xE2\x88\xA3", K_REL}, {"min", "min", K_FUNC}, {"mod", "mod", K_FUNC},
    {"mp", "\xE2\x88\x93", K_OP}, {"mu", "\xCE\xBC", K_ORD}, {"nabla", "\xE2\x88\x87", K_ORD},
    {"ne", "\xE2\x89\xA0", K_REL}, {"neg", "\xC2\xAC", K_ORD}, {"neq", "\xE2\x89\xA0", K_REL},
    {"ni", "\xE2\x88\x8B", K_REL}, {"notin", "\xE2\x88\x89", K_REL}, {"nu", "\xCE\xBD", K_ORD},
    {"odot", "\xE2\x8A\x99", K_OP}, {"oint", "\xE2\x88\xAE", K_BIG}, {"omega", "\xCF\x89", K_ORD},
    {"ominus", "\xE2\x8A\x96", K_OP}, {"oplus", "\xE2\x8A\x95", K_OP}, {"oslash", "\xE2\x8A\x98", K_OP},
    {"otimes", "\xE2\x8A\x97", K_OP}, {"parallel", "\xE2\x88\xA5", K_REL}, {"partial", "\xE2\x88\x82", K_ORD},
    {"perp", "\xE2\x8A\xA5", K_REL}, {"phi", "\xCF\x95", K_ORD}, {"pi", "\xCF\x80", K_ORD},
    {"pm", "\xC2\xB1", K_OP}, {"prec", "\xE2\x89\xBA", K_REL}, {"preceq", "\xE2\xAA\xAF", K_REL},
    {"prime", "\xE2\x80\xB2", K_ORD}, {"prod", "\xE2\x88\x8F", K_BIG}, {"propto", "\xE2\x88\x9D", K_REL},
    {"psi", "\xCF\x88", K_ORD}, {"qed", "\xE2\x88\x8E", K_ORD}, {"rangle", "\xE2\x9F\xA9", K_CLOSE},
    {"rbrace", "}", K_CLOSE}, {"rceil", "\xE2\x8C\x89", K_CLOSE}, {"rfloor", "\xE2\x8C\x8B", K_CLOSE},
    {"rho", "\xCF\x81", K_ORD}, {"rightarrow", "\xE2\x86\x92", K_REL}, {"sec", "sec", K_FUNC},
    {"setminus", "\xE2\x88\x96", K_OP}, {"sigma", "\xCF\x83", K_ORD}, {"sim", "\xE2\x88\xBC", K_REL},
    {"simeq", "\xE2\x89\x83", K_REL}, {"sin", "sin", K_FUNC}, {"sinh", "sinh", K_FUNC},
    {"star", "\xE2\x8B\x86", K_OP}, {"subset", "\xE2\x8A\x82", K_REL}, {"subseteq", "\xE2\x8A\x86", K_REL},
    {"succ", "\xE2\x89\xBB", K_REL}, {"succeq", "\xE2\xAA\xB0", K_REL}, {"sum", "\xE2\x88\x91", K_BIG},
    {"sup", "sup", K_FUNC}, {"supset", "\xE2\x8A\x83", K_REL}, {"supseteq", "\xE2\x8A\x87", K_REL},
    {"surd", "\xE2\x88\x9A", K_ORD}, {"tan", "tan", K_FUNC}, {"tanh", "tanh", K_FUNC},
    {"tau", "\xCF\x84", K_ORD}, {"therefore", "\xE2\x88\xB4", K_REL}, {"theta", "\xCE\xB8", K_ORD},
    {"times", "\xC3\x97", K_OP}, {"to", "\xE2\x86\x92", K_REL}, {"top", "\xE2\x8A\xA4", K_ORD},
    {"triangle", "\xE2\x96\xB3", K_ORD}, {"uparrow", "\xE2\x86\x91", K_REL}, {"upsilon", "\xCF\x85", K_ORD},
    {"varepsilon", "\xCE\xB5", K_ORD}, {"varnothing", "\xE2\x88\x85", K_ORD}, {"varphi", "\xCF\x86", K_ORD},
    {"varpi", "\xCF\x96", K_ORD}, {"varrho", "\xCF\xB1", K_ORD}, {"varsigma", "\xCF\x82", K_ORD},
    {"vartheta", "\xCF\x91", K_ORD}, {"vdots", "\xE2\x8B\xAE", K_ORD}, {"vee", "\xE2\x88\xA8", K_OP},
    {"wedge", "\xE2\x88\xA7", K_OP}, {"xi", "\xCE\xBE", K_ORD}, {"zeta", "\xCE\xB6", K_ORD},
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

/* Lower-case Greek letters are italic in TeX; the rest of the table is not. */
static bool greek_lower(const Sym *s)
{
    return s->kind == K_ORD && (unsigned char)s->text[0] >= 0xCE && (unsigned char)s->text[0] <= 0xCF &&
           SDL_islower((unsigned char)s->name[0]);
}

/* ------------------------------------------------------------ parser -- */

typedef struct P {
    const char *s;
    size_t i, n;
    bool display;
    int depth;
} P;

typedef struct Ctx {
    uint16_t style;       /* ST_SUB / ST_SUP / ST_BOLD from outside */
    enum { F_MATH, F_TEXT, F_RM, F_BB, F_BF, F_IT } font;
} Ctx;

static bool scripted(const Ctx *c) { return (c->style & (ST_SUB | ST_SUP)) != 0; }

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

typedef struct State {
    int last;             /* K_* of the last thing emitted, -1 = nothing yet */
} State;

static void parse_list(P *p, Out *o, const Ctx *c, State *st, char until);
static void parse_atom(P *p, Out *o, const Ctx *c, State *st);

/* Operators and relations get spaces around them, except in scripts and
 * when an operator is unary ("-x", "(+1)"). */
static void emit_op(Out *o, const Ctx *c, State *st, const char *text, int kind)
{
    const bool unary = kind == K_OP && (st->last < 0 || st->last == K_OP || st->last == K_REL ||
                                        st->last == K_OPEN || st->last == K_PUNCT || st->last == K_BIG);
    if (scripted(c) || unary) {
        out_str(o, text, c->style);
    } else {
        if (!out_ends_with_space(o)) out_str(o, " ", c->style);
        out_str(o, text, c->style);
        out_str(o, " ", c->style);
    }
    st->last = unary ? K_ORD : kind;
}

static void emit_ord(Out *o, const Ctx *c, State *st, const char *text, size_t n, bool italic)
{
    uint16_t style = c->style;
    if (st->last == K_FUNC && !out_ends_with_space(o)) out_str(o, " ", c->style); /* \sin x */
    if (c->font == F_BF) style |= ST_BOLD;
    else if (italic || c->font == F_IT) style |= ST_ITALIC;
    out_text(o, text, n, style);
    st->last = K_ORD;
}

/* A {group} or a single token, into its own Out (for \frac, \sqrt, ...). */
static void parse_arg(P *p, Out *o, const Ctx *c)
{
    State st = {-1};
    skip_space(p);
    if (p->i < p->n && p->s[p->i] == '{') {
        p->i++;
        parse_list(p, o, c, &st, '}');
    } else {
        parse_atom(p, o, c, &st);
    }
}

/* Raw text of a {group} (for \text, \begin{name}). */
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
    *b = k;
    p->i = k < p->n ? k + 1 : k;
    return true;
}

/* Needs parentheses as part of a one-line fraction: more than one "thing". */
static bool compound(const Out *o)
{
    size_t chars = 0;
    for (size_t k = 0; k < o->len; ++k) {
        unsigned char ch = (unsigned char)o->buf[k];
        if ((ch & 0xC0) == 0x80) continue;
        if (ch == ' ' || ch == '+' || ch == '-' || ch == '/' || ch == '=' || ch == ',') return true;
        chars++;
    }
    if (chars <= 1) return false;
    /* A number ("10", "2.5") or one word of letters reads fine alone. */
    bool digits = true, letters = chars <= 3;
    for (size_t k = 0; k < o->len; ++k) {
        unsigned char ch = (unsigned char)o->buf[k];
        if (!(SDL_isdigit(ch) || ch == '.')) digits = false;
        if (!SDL_isalpha(ch)) letters = false;
    }
    if (digits || letters) return false;
    return chars > 3;
}

static void emit_wrapped(Out *o, const Ctx *c, const Out *part)
{
    const bool paren = compound(part);
    if (paren) out_str(o, "(", c->style);
    out_append(o, part);
    if (paren) out_str(o, ")", c->style);
}

/* x_1, x^2, x_{i}^{n}: scripts after the thing just emitted. */
static void parse_script(P *p, Out *o, const Ctx *c, char kind)
{
    Ctx inner = *c;
    /* Scripts do not nest: a script in a script keeps its level. */
    if (!(c->style & (ST_SUB | ST_SUP))) inner.style |= kind == '_' ? ST_SUB : ST_SUP;
    if (inner.font == F_TEXT) inner.font = F_MATH;
    Out part = {0};
    parse_arg(p, &part, &inner);
    out_append(o, &part);
    out_free(&part);
}

static void put_accent(Out *o, const Out *part, uint32_t combining)
{
    out_append(o, part);
    /* On a single character, a combining mark; else nothing (x̂ vs abc). */
    size_t chars = 0;
    for (size_t k = 0; k < part->len; ++k) chars += ((unsigned char)part->buf[k] & 0xC0) != 0x80;
    if (chars == 1 && part->count) out_cp(o, combining, part->runs[part->count - 1].style);
}

static void parse_command(P *p, Out *o, const Ctx *c, State *st)
{
    const size_t at = p->i + 1;
    const size_t n = command_len(p, at);
    const char *name = p->s + at;
    p->i = at + n;
#define IS(lit) (n == sizeof(lit) - 1 && SDL_strncmp(name, lit, n) == 0)
    if (n == 0) return;
    if (n == 1 && !SDL_isalpha((unsigned char)name[0])) {
        switch (name[0]) {
        case ',': case ':': case '>': case ' ': out_str(o, " ", c->style); return;
        case ';': out_str(o, " ", c->style); return;
        case '!': return;
        case '\\': /* line break in display math */
            if (p->display) { out_str(o, "\n", 0); st->last = -1; }
            else out_str(o, " ", c->style);
            return;
        case '{': emit_ord(o, c, st, "{", 1, false); st->last = K_OPEN; return;
        case '}': emit_ord(o, c, st, "}", 1, false); st->last = K_CLOSE; return;
        case '|': emit_ord(o, c, st, "\xE2\x80\x96", 3, false); return;
        default: emit_ord(o, c, st, name, 1, false); return; /* \% \$ \# \& \_ */
        }
    }
    if (IS("quad")) { out_str(o, "  ", c->style); return; }
    if (IS("qquad")) { out_str(o, "    ", c->style); return; }
    if (IS("left") || IS("right") || IS("big") || IS("Big") || IS("bigg") || IS("Bigg") ||
        IS("bigl") || IS("bigr") || IS("Bigl") || IS("Bigr") || IS("middle") ||
        IS("displaystyle") || IS("textstyle") || IS("scriptstyle") || IS("limits") || IS("nolimits") ||
        IS("nonumber") || IS("notag")) {
        skip_space(p);
        if (p->i < p->n && p->s[p->i] == '.') p->i++; /* \left. : no delimiter */
        return;
    }
    if (IS("frac") || IS("dfrac") || IS("tfrac") || IS("cfrac")) {
        Out num = {0}, den = {0};
        Ctx inner = *c;
        if (inner.font == F_TEXT) inner.font = F_MATH;
        parse_arg(p, &num, &inner);
        parse_arg(p, &den, &inner);
        emit_wrapped(o, c, &num);
        out_str(o, "/", c->style);
        emit_wrapped(o, c, &den);
        out_free(&num);
        out_free(&den);
        st->last = K_ORD;
        return;
    }
    if (IS("binom")) {
        Out a = {0}, b = {0};
        parse_arg(p, &a, c);
        parse_arg(p, &b, c);
        out_str(o, "C(", c->style);
        out_append(o, &a);
        out_str(o, ", ", c->style);
        out_append(o, &b);
        out_str(o, ")", c->style);
        out_free(&a);
        out_free(&b);
        st->last = K_ORD;
        return;
    }
    if (IS("sqrt")) {
        skip_space(p);
        if (p->i < p->n && p->s[p->i] == '[') { /* \sqrt[3]{x}: ³√x */
            size_t k = ++p->i;
            while (k < p->n && p->s[k] != ']') k++;
            Ctx sup = *c;
            if (!scripted(c)) sup.style |= ST_SUP;
            out_text(o, p->s + p->i, k - p->i, sup.style);
            p->i = k < p->n ? k + 1 : k;
        }
        Out arg = {0};
        parse_arg(p, &arg, c);
        out_str(o, "\xE2\x88\x9A", c->style); /* √ */
        emit_wrapped(o, c, &arg);
        out_free(&arg);
        st->last = K_ORD;
        return;
    }
    if (IS("text") || IS("textrm") || IS("textnormal") || IS("mbox") || IS("textup") || IS("textsf") ||
        IS("texttt")) {
        size_t a = 0, b = 0;
        if (raw_arg(p, &a, &b)) {
            Ctx t = *c;
            t.font = F_TEXT;
            P sub = {p->s, a, b, p->display, p->depth + 1};
            State s2 = {-1};
            parse_list(&sub, o, &t, &s2, 0);
            st->last = K_ORD;
        }
        return;
    }
    if (IS("mathrm") || IS("operatorname") || IS("mathsf") || IS("mathtt") || IS("rm") ||
        IS("mathbb") || IS("mathbf") || IS("textbf") || IS("boldsymbol") || IS("bm") || IS("mathit") ||
        IS("textit") || IS("emph") || IS("mathcal") || IS("mathscr") || IS("mathfrak")) {
        Ctx t = *c;
        t.font = IS("mathbb") ? F_BB : (IS("mathbf") || IS("textbf") || IS("boldsymbol") || IS("bm")) ? F_BF
               : (IS("mathit") || IS("textit") || IS("emph") || IS("mathcal") || IS("mathscr") || IS("mathfrak")) ? F_IT
               : F_RM;
        const bool func = IS("operatorname");
        Out part = {0};
        parse_arg(p, &part, &t);
        if (func && !out_ends_with_space(o) && st->last != K_OPEN) out_str(o, " ", c->style);
        out_append(o, &part);
        out_free(&part);
        st->last = func ? K_FUNC : K_ORD;
        return;
    }
    if (IS("hat") || IS("widehat") || IS("bar") || IS("overline") || IS("vec") || IS("overrightarrow") ||
        IS("dot") || IS("ddot") || IS("tilde") || IS("widetilde") || IS("underline")) {
        const uint32_t mark = (IS("hat") || IS("widehat")) ? 0x302 : (IS("bar") || IS("overline")) ? 0x305
                            : (IS("vec") || IS("overrightarrow")) ? 0x20D7 : IS("dot") ? 0x307
                            : IS("ddot") ? 0x308 : IS("underline") ? 0x332 : 0x303;
        Out part = {0};
        parse_arg(p, &part, c);
        put_accent(o, &part, mark);
        out_free(&part);
        st->last = K_ORD;
        return;
    }
    if (IS("begin") || IS("end")) {
        size_t a = 0, b = 0;
        raw_arg(p, &a, &b);
        /* Matrices and aligned equations: rows become lines. */
        if (IS("begin") && b > a && (SDL_strncmp(p->s + a, "array", 5) == 0)) {
            size_t x = 0, y = 0;
            raw_arg(p, &x, &y); /* column spec */
        }
        return;
    }
    if (IS("not")) { /* \not= -> ≠, \not\in -> ∉ */
        skip_space(p);
        if (p->i < p->n && p->s[p->i] == '=') { p->i++; emit_op(o, c, st, "\xE2\x89\xA0", K_REL); return; }
        Out part = {0};
        State s2 = {-1};
        parse_atom(p, &part, c, &s2);
        put_accent(o, &part, 0x338);
        out_free(&part);
        st->last = K_REL;
        return;
    }
    if (IS("pmod")) {
        Out part = {0};
        parse_arg(p, &part, c);
        out_str(o, " (mod ", c->style);
        out_append(o, &part);
        out_str(o, ")", c->style);
        out_free(&part);
        st->last = K_CLOSE;
        return;
    }
    const Sym *sym = find_sym(name, n);
    if (!sym) { /* unknown: shown as written, so nothing is lost */
        out_text(o, p->s + at - 1, n + 1, c->style);
        st->last = K_ORD;
        return;
    }
    switch (sym->kind) {
    case K_OP: case K_REL: emit_op(o, c, st, sym->text, sym->kind); break;
    case K_FUNC:
        if (st->last == K_ORD || st->last == K_CLOSE || st->last == K_FUNC) {
            if (!out_ends_with_space(o)) out_str(o, " ", c->style);
        }
        out_str(o, sym->text, c->style);
        st->last = K_FUNC;
        break;
    case K_BIG:
        if (!scripted(c) && !out_ends_with_space(o) && st->last >= 0 && st->last != K_OPEN) out_str(o, " ", c->style);
        out_str(o, sym->text, c->style);
        st->last = K_BIG;
        break;
    case K_OPEN: case K_CLOSE:
        out_str(o, sym->text, c->style);
        st->last = sym->kind;
        break;
    default:
        emit_ord(o, c, st, sym->text, SDL_strlen(sym->text), greek_lower(sym) && c->font != F_RM && c->font != F_TEXT);
        break;
    }
#undef IS
}

static void bb_letter(Out *o, const Ctx *c, char ch)
{
    static const struct { char c; uint32_t cp; } special[] = {
        {'C', 0x2102}, {'H', 0x210D}, {'N', 0x2115}, {'P', 0x2119}, {'Q', 0x211A}, {'R', 0x211D}, {'Z', 0x2124},
    };
    for (size_t i = 0; i < SDL_arraysize(special); ++i) {
        if (special[i].c == ch) { out_cp(o, special[i].cp, c->style); return; }
    }
    if (ch >= 'A' && ch <= 'Z') out_cp(o, 0x1D538 + (uint32_t)(ch - 'A'), c->style);
    else if (ch >= 'a' && ch <= 'z') out_cp(o, 0x1D552 + (uint32_t)(ch - 'a'), c->style);
    else if (ch >= '0' && ch <= '9') out_cp(o, 0x1D7D8 + (uint32_t)(ch - '0'), c->style);
    else out_text(o, &ch, 1, c->style);
}

static void parse_atom(P *p, Out *o, const Ctx *c, State *st)
{
    if (c->font != F_TEXT) skip_space(p);
    if (p->i >= p->n) return;
    const char ch = p->s[p->i];
    if (c->font == F_TEXT) { /* \text{...}: plain text, spaces kept */
        if (ch == '\\') { parse_command(p, o, c, st); return; }
        if (ch == '$') { /* \text{if $x$}: math inside text */
            size_t k = p->i + 1;
            while (k < p->n && p->s[k] != '$') k++;
            Ctx m = *c;
            m.font = F_MATH;
            P sub = {p->s, p->i + 1, k, p->display, p->depth + 1};
            State s2 = {-1};
            parse_list(&sub, o, &m, &s2, 0);
            p->i = k < p->n ? k + 1 : k;
            return;
        }
        if (ch == '{' || ch == '}') { p->i++; return; }
        out_text(o, &ch, 1, c->style);
        p->i++;
        return;
    }
    if (ch == '\\') { parse_command(p, o, c, st); return; }
    if (ch == '{') {
        p->i++;
        parse_list(p, o, c, st, '}');
        return;
    }
    p->i++;
    if (SDL_isalpha((unsigned char)ch)) {
        if (c->font == F_BB) { bb_letter(o, c, ch); st->last = K_ORD; return; }
        emit_ord(o, c, st, &ch, 1, c->font == F_MATH);
        return;
    }
    if (SDL_isdigit((unsigned char)ch) || ch == '.') {
        if (c->font == F_BB && ch != '.') { bb_letter(o, c, ch); st->last = K_ORD; return; }
        emit_ord(o, c, st, &ch, 1, false);
        return;
    }
    if ((unsigned char)ch >= 0x80) { /* UTF-8 as written: copy the whole character */
        size_t k = p->i;
        while (k < p->n && ((unsigned char)p->s[k] & 0xC0) == 0x80) k++;
        emit_ord(o, c, st, p->s + p->i - 1, k - p->i + 1, false);
        p->i = k;
        return;
    }
    switch (ch) {
    case '+': emit_op(o, c, st, "+", K_OP); break;
    case '-': emit_op(o, c, st, "\xE2\x88\x92", K_OP); break; /* − */
    case '*': emit_op(o, c, st, "\xE2\x88\x97", K_OP); break;
    case '/': out_str(o, "/", c->style); st->last = K_PUNCT; break;
    case '=': emit_op(o, c, st, "=", K_REL); break;
    case '<': emit_op(o, c, st, "<", K_REL); break;
    case '>': emit_op(o, c, st, ">", K_REL); break;
    case ':': emit_op(o, c, st, ":", K_REL); break;
    case ',': case ';':
        out_text(o, &ch, 1, c->style);
        if (!scripted(c)) out_str(o, " ", c->style);
        st->last = K_PUNCT;
        break;
    case '\'': out_str(o, "\xE2\x80\xB2", c->style); st->last = K_ORD; break; /* ′ */
    case '~': out_str(o, "\xC2\xA0", c->style); break;
    case '(': case '[': out_text(o, &ch, 1, c->style); st->last = K_OPEN; break;
    case ')': case ']': out_text(o, &ch, 1, c->style); st->last = K_CLOSE; break;
    case '|': out_text(o, &ch, 1, c->style); st->last = st->last == K_ORD || st->last == K_CLOSE ? K_CLOSE : K_OPEN; break;
    case '&': if (!out_ends_with_space(o)) out_str(o, " ", c->style); break; /* alignment */
    case '_': case '^': parse_script(p, o, c, ch); break;
    case '}': break;
    default: out_text(o, &ch, 1, c->style); st->last = K_ORD; break;
    }
}

static void parse_list(P *p, Out *o, const Ctx *c, State *st, char until)
{
    if (p->depth > 32) { p->i = p->n; return; }
    p->depth++;
    while (p->i < p->n) {
        if (c->font != F_TEXT) skip_space(p);
        if (p->i >= p->n) break;
        if (until && p->s[p->i] == until) { p->i++; break; }
        const size_t before = p->i;
        parse_atom(p, o, c, st);
        if (p->i == before) p->i++; /* never stall */
    }
    p->depth--;
}

void math_render(const char *src, size_t n, bool display, MathEmit emit, void *ud)
{
    P p = {src, 0, n, display, 0};
    Ctx c = {0, F_MATH};
    State st = {-1};
    Out o = {0};
    parse_list(&p, &o, &c, &st, 0);
    /* Trim spaces at the ends (from operators at the edges). */
    size_t lead = 0;
    while (lead < o.len && o.buf[lead] == ' ') lead++;
    size_t end = o.len;
    while (end > lead && o.buf[end - 1] == ' ') end--;
    for (uint32_t r = 0; r < o.count; ++r) {
        size_t a = o.runs[r].start, b = a + o.runs[r].len;
        if (a < lead) a = lead;
        if (b > end) b = end;
        if (b > a) emit(ud, o.buf + a, b - a, o.runs[r].style);
    }
    out_free(&o);
}

bool math_inline_ok(const char *src, size_t n, size_t delim, char next)
{
    if (n <= 2 * delim) return false;
    const char first = src[delim], last = src[n - delim - 1];
    if (first == ' ' || first == '\t' || first == '\n' || first == '\r') return false;
    if (last == ' ' || last == '\t' || last == '\n' || last == '\r') return false;
    if (delim == 1 && next >= '0' && next <= '9') return false;
    return true;
}

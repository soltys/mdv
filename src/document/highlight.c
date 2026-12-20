#include "highlight.h"
#include "document_internal.h"
#include "regex.h"
#include "timing.h"

#include <SDL3/SDL.h>
#include <tree_sitter/api.h>

#define GRAMMAR(id) \
    const TSLanguage *tree_sitter_##id(void); \
    extern const unsigned char mdv_query_##id[]; \
    extern const size_t mdv_query_##id##_len;
GRAMMAR(c)
GRAMMAR(cpp)
GRAMMAR(python)
GRAMMAR(javascript)
GRAMMAR(json)
GRAMMAR(bash)
GRAMMAR(rust)
GRAMMAR(c_sharp)
GRAMMAR(lua)
GRAMMAR(yaml)
GRAMMAR(go)
GRAMMAR(powershell)
GRAMMAR(xml)
GRAMMAR(bicep)
GRAMMAR(razor)
GRAMMAR(css)
GRAMMAR(html)
GRAMMAR(markdown)
GRAMMAR(markdown_inline)

struct Lang;

/* Another language inside this one: the text of every `child` node (the
 * node itself when NULL) under a `parent` node is highlighted as `lang`
 * (an alias), on top of the outer colours. "@fence" as lang: a Markdown
 * fenced block in the language its info string names. */
typedef struct Injection {
    const char *parent;
    const char *child;
    const char *lang;
} Injection;

/* Languages without a tree-sitter grammar: a small hand-written lexer that
 * sets one class per byte. */
typedef void (*Lexer)(const char *code, size_t len, uint8_t *cls);

typedef struct Lang {
    const char *aliases;     /* space-separated, lower case */
    const TSLanguage *(*language)(void);
    const unsigned char *query;
    const size_t *query_len;
    const unsigned char *base_query;  /* prepended (C++ inherits C) */
    const size_t *base_query_len;
    void *compiled;          /* TSQuery*, set once (atomic) */
    void *classes;           /* uint8_t per capture id */
    bool last_wins;          /* query written for Neovim: later patterns override */
    const Injection *injections; /* NULL-terminated by parent == NULL */
    Lexer lexer;             /* instead of a grammar */
} Lang;

static const Injection markdown_injections[] = {
    {"atx_heading", "inline", "markdown_inline"},
    {"paragraph", "inline", "markdown_inline"},
    {"pipe_table_cell", NULL, "markdown_inline"},
    {"fenced_code_block", "code_fence_content", "@fence"},
    {NULL, NULL, NULL},
};

static const Injection html_injections[] = {
    {"style_element", "raw_text", "css"},
    {"script_element", "raw_text", "javascript"},
    {NULL, NULL, NULL},
};

static void lex_gherkin(const char *code, size_t len, uint8_t *cls);

#define L(id, aliases) {aliases, tree_sitter_##id, mdv_query_##id, &mdv_query_##id##_len, NULL, NULL, NULL, NULL, false, NULL, NULL}
static Lang langs[] = {
    L(c, "c h"),
    {"cpp c++ cc cxx hpp hh h++", tree_sitter_cpp, mdv_query_cpp, &mdv_query_cpp_len,
     mdv_query_c, &mdv_query_c_len, NULL, NULL, false, NULL, NULL},
    L(python, "python py python3 py3 gyp"),
    L(javascript, "javascript js jsx mjs cjs node"),
    L(json, "json jsonc json5 geojson"),
    L(bash, "bash sh shell zsh console shellscript"),
    L(rust, "rust rs"),
    L(c_sharp, "csharp cs c# c-sharp"),
    /* tree-sitter-razor's query starts with "; inherits: c_sharp". */
    {"razor cshtml blazor", tree_sitter_razor, mdv_query_razor, &mdv_query_razor_len,
     mdv_query_c_sharp, &mdv_query_c_sharp_len, NULL, NULL, false, NULL, NULL},
    L(lua, "lua luau"),
    L(go, "go golang"),
    L(powershell, "powershell ps1 psm1 psd1 pwsh posh"),
    L(xml, "xml xsd xsl xslt xhtml svg rss atom xaml axaml csproj vbproj fsproj "
           "vcxproj props targets nuspec resx plist wsdl manifest"),
    /* tree-sitter-yaml lists the generic @string before the @property keys. */
    /* tree-sitter-bicep's query is written for Neovim too. */
    {"bicep bicepparam", tree_sitter_bicep, mdv_query_bicep, &mdv_query_bicep_len, NULL, NULL, NULL, NULL, true, NULL, NULL},
    {"yaml yml frontmatter", tree_sitter_yaml, mdv_query_yaml, &mdv_query_yaml_len, NULL, NULL, NULL, NULL, true, NULL, NULL},
    L(css, "css"),
    {"html htm", tree_sitter_html, mdv_query_html, &mdv_query_html_len, NULL, NULL, NULL, NULL, false,
     html_injections, NULL},
    {"markdown md mkd mdown", tree_sitter_markdown, mdv_query_markdown, &mdv_query_markdown_len,
     NULL, NULL, NULL, NULL, false, markdown_injections, NULL},
    /* Only injected (inline text of ```markdown blocks); no fence name. */
    {"markdown_inline", tree_sitter_markdown_inline, mdv_query_markdown_inline, &mdv_query_markdown_inline_len,
     NULL, NULL, NULL, NULL, false, NULL, NULL},
    {"gherkin feature cucumber", NULL, NULL, NULL, NULL, NULL, NULL, NULL, false, NULL, lex_gherkin},
};

static Lang *find_lang(const char *name, size_t n)
{
    char key[32];
    if (n == 0 || n >= sizeof(key)) return NULL;
    for (size_t i = 0; i < n; ++i) key[i] = (char)SDL_tolower((unsigned char)name[i]);
    key[n] = 0;
    for (size_t i = 0; i < SDL_arraysize(langs); ++i) {
        const char *a = langs[i].aliases;
        while (*a) {
            const char *e = a;
            while (*e && *e != ' ') e++;
            if ((size_t)(e - a) == n && SDL_memcmp(a, key, n) == 0) return &langs[i];
            a = *e ? e + 1 : e;
        }
    }
    return NULL;
}

/* A capture that colours nothing: plain variables. Not letting them claim
 * bytes matters because queries written for Neovim list `(identifier)
 * @variable` first and expect later, more specific patterns to win. */
#define HL_SKIP 0xFF

/* Capture name -> class, following Catppuccin's tree-sitter groups. The
 * most specific name comes first; "a.b" also matches "a.b.c". Older
 * nvim-treesitter names (@include, @repeat, @field, ...) are mapped too. */
static const struct { const char *name; uint8_t cls; } CAPTURES[] = {
    /* Markdown (queries/markdown*.scm), as Catppuccin colours it. */
    {"markup.heading.table", HL_PROPERTY},
    {"markup.heading", HL_VARIABLE_BUILTIN},
    {"markup.list", HL_CHARACTER},
    {"markup.quote", HL_PARAMETER},
    {"markup.raw", HL_CHARACTER},
    {"markup.link.url", HL_FUNCTION},
    {"markup.link", HL_LABEL},
    {"markup.italic", HL_PARAMETER},
    {"markup.strong", HL_PARAMETER},
    {"markup.strikethrough", HL_COMMENT},
    {"markup.math", HL_FUNCTION},
    {"markup.html", HL_TAG},
    {"variable.builtin", HL_VARIABLE_BUILTIN},
    {"variable.parameter", HL_PARAMETER},
    {"variable.member", HL_PROPERTY},
    {"variable", HL_SKIP},
    /* Neovim's spell-check markers ride along with real captures
     * ("(comment) @comment @spell") and must not undo them. */
    {"spell", HL_SKIP},
    {"nospell", HL_SKIP},
    {"parameter", HL_PARAMETER},
    {"field", HL_PROPERTY},
    {"property", HL_PROPERTY},
    {"constant.macro", HL_KEYWORD},
    {"constant", HL_CONSTANT},
    {"module", HL_TYPE},
    {"namespace", HL_TYPE},
    {"label", HL_LABEL},
    {"string.documentation", HL_CHARACTER},
    {"string.regexp", HL_SPECIAL},
    {"string.regex", HL_SPECIAL},
    {"string.escape", HL_SPECIAL},
    {"string.special.symbol", HL_SYMBOL},
    {"string.special.url", HL_FUNCTION},
    {"string.special", HL_SPECIAL},
    {"string", HL_STRING},
    {"escape", HL_SPECIAL},
    {"embedded", HL_NONE},
    {"character.special", HL_SPECIAL},
    {"character", HL_CHARACTER},
    {"boolean", HL_NUMBER},
    {"number", HL_NUMBER},
    {"float", HL_NUMBER},
    {"type.builtin", HL_KEYWORD},
    {"type", HL_TYPE},
    {"storageclass", HL_TYPE},
    {"structure", HL_TYPE},
    {"attribute", HL_CONSTANT},
    {"function.builtin", HL_FUNCTION_BUILTIN},
    {"function.macro", HL_SPECIAL},
    {"function", HL_FUNCTION},
    {"method", HL_FUNCTION},
    {"constructor", HL_TYPE},
    {"keyword.conditional.ternary", HL_OPERATOR},
    {"keyword.directive", HL_SPECIAL},
    {"keyword", HL_KEYWORD},
    {"preproc", HL_SPECIAL},
    {"define", HL_SPECIAL},
    {"include", HL_KEYWORD},
    {"repeat", HL_KEYWORD},
    {"conditional", HL_KEYWORD},
    {"exception", HL_KEYWORD},
    {"operator", HL_OPERATOR},
    {"punctuation.special", HL_SPECIAL},
    {"punctuation", HL_PUNCTUATION},
    {"delimiter", HL_PUNCTUATION},
    {"comment", HL_COMMENT},
    {"tag.attribute", HL_ATTRIBUTE},
    {"tag.delimiter", HL_CHARACTER},
    {"tag", HL_TAG},
};

static uint8_t class_for(const char *name, uint32_t n)
{
    for (size_t i = 0; i < SDL_arraysize(CAPTURES); ++i) {
        size_t k = SDL_strlen(CAPTURES[i].name);
        if (n >= k && SDL_memcmp(name, CAPTURES[i].name, k) == 0 && (n == k || name[k] == '.'))
            return CAPTURES[i].cls;
    }
    return HL_NONE;
}

/* Compiles a language's query once; safe to race (loser frees its copy). */
static TSQuery *get_query(Lang *l, uint8_t **classes)
{
    TSQuery *q = SDL_GetAtomicPointer(&l->compiled);
    if (q) {
        *classes = SDL_GetAtomicPointer(&l->classes);
        return q;
    }
    /* NULL only if the grammar's packed parse tables could not be unpacked. */
    const TSLanguage *language = l->language();
    if (!language) return NULL;
    size_t base_len = l->base_query ? *l->base_query_len : 0;
    size_t len = *l->query_len;
    char *src = SDL_malloc(base_len + len + 2);
    if (base_len) SDL_memcpy(src, l->base_query, base_len);
    src[base_len] = '\n';
    SDL_memcpy(src + base_len + 1, l->query, len);
    src[base_len + 1 + len] = 0;

    uint32_t err_off;
    TSQueryError err;
    TIMING_MARK("(highlight setup)");
    q = ts_query_new(language, src, (uint32_t)(base_len + 1 + len), &err_off, &err);
    if (!q && base_len) { /* base query not compatible: use the language's own */
        q = ts_query_new(language, (const char *)l->query, (uint32_t)len, &err_off, &err);
    }
    SDL_free(src);
    TIMING_MARK("compile highlight query [%s]", l->aliases);
    if (!q) return NULL;

    uint32_t nc = ts_query_capture_count(q);
    uint8_t *cls = SDL_malloc(nc ? nc : 1);
    for (uint32_t i = 0; i < nc; ++i) {
        uint32_t n;
        const char *name = ts_query_capture_name_for_id(q, i, &n);
        cls[i] = class_for(name, n);
    }
    /* Both arrays are the same for every copy of the query; the first one
     * published stays. Classes go first, so whoever sees `compiled` set
     * also sees them. */
    if (!SDL_CompareAndSwapAtomicPointer(&l->classes, NULL, cls)) SDL_free(cls);
    if (!SDL_CompareAndSwapAtomicPointer(&l->compiled, NULL, q)) {
        ts_query_delete(q);
        q = SDL_GetAtomicPointer(&l->compiled);
    }
    *classes = SDL_GetAtomicPointer(&l->classes);
    return q;
}

static const TSNode *capture_node(const TSQueryMatch *m, uint32_t id)
{
    for (uint16_t i = 0; i < m->capture_count; ++i) {
        if (m->captures[i].index == id) return &m->captures[i].node;
    }
    return NULL;
}

static bool node_text_eq(const char *code, TSNode n, const char *s, uint32_t len)
{
    uint32_t a = ts_node_start_byte(n), b = ts_node_end_byte(n);
    return b - a == len && SDL_memcmp(code + a, s, len) == 0;
}

/* Evaluates #eq? #not-eq? #match? #not-match? #any-of?; others pass. */
static bool predicates_ok(TSQuery *q, const TSQueryMatch *m, const char *code)
{
    uint32_t steps;
    const TSQueryPredicateStep *p = ts_query_predicates_for_pattern(q, m->pattern_index, &steps);
    uint32_t i = 0;
    while (i < steps) {
        uint32_t j = i;
        while (j < steps && p[j].type != TSQueryPredicateStepTypeDone) j++;
        /* predicate is p[i..j) */
        if (j - i >= 2 && p[i].type == TSQueryPredicateStepTypeString) {
            uint32_t nl;
            const char *name = ts_query_string_value_for_id(q, p[i].value_id, &nl);
            bool neg = nl > 4 && SDL_memcmp(name, "not-", 4) == 0;
            const char *base = neg ? name + 4 : name;
            const TSNode *node = p[i + 1].type == TSQueryPredicateStepTypeCapture
                                     ? capture_node(m, p[i + 1].value_id) : NULL;
            if (node) {
                bool result = true;
                if (SDL_strncmp(base, "eq?", 3) == 0 && j - i >= 3) {
                    if (p[i + 2].type == TSQueryPredicateStepTypeString) {
                        uint32_t sl;
                        const char *s = ts_query_string_value_for_id(q, p[i + 2].value_id, &sl);
                        result = node_text_eq(code, *node, s, sl);
                    } else {
                        const TSNode *other = capture_node(m, p[i + 2].value_id);
                        if (other) {
                            uint32_t a = ts_node_start_byte(*other), b = ts_node_end_byte(*other);
                            result = node_text_eq(code, *node, code + a, b - a);
                        }
                    }
                } else if (SDL_strncmp(base, "match?", 6) == 0 && j - i >= 3 &&
                           p[i + 2].type == TSQueryPredicateStepTypeString) {
                    uint32_t sl;
                    const char *pat = ts_query_string_value_for_id(q, p[i + 2].value_id, &sl);
                    uint32_t a = ts_node_start_byte(*node), b = ts_node_end_byte(*node);
                    int r = regex_search(pat, code + a, b - a);
                    if (r < 0) return false; /* unsupported pattern: skip the match */
                    result = r == 1;
                } else if (SDL_strncmp(base, "any-of?", 7) == 0) {
                    result = false;
                    for (uint32_t k = i + 2; k < j; ++k) {
                        uint32_t sl;
                        const char *s = ts_query_string_value_for_id(q, p[k].value_id, &sl);
                        if (node_text_eq(code, *node, s, sl)) { result = true; break; }
                    }
                } else if (SDL_strncmp(base, "lua-match?", 10) == 0) {
                    return false; /* Lua patterns are not supported */
                }
                if (neg) result = !result;
                if (!result) return false;
            }
        }
        i = j + 1;
    }
    return true;
}

/* ---------------------------------------------------------- cache -- */

/* Recent results by (language, code). Parser threads can overlap (file load
 * and live preview), hence the lock. */
#define CACHE_SLOTS 64
typedef struct CacheEntry { uint64_t key; size_t len; Span *spans; uint32_t count; } CacheEntry;
static CacheEntry cache[CACHE_SLOTS];
static uint32_t cache_next;
static SDL_SpinLock cache_lock;

static uint64_t cache_key(const Lang *l, const char *code, size_t len)
{
    uint64_t h = 1469598103934665603ull ^ (uint64_t)(uintptr_t)l;
    for (size_t i = 0; i < len; ++i) { h ^= (unsigned char)code[i]; h *= 1099511628211ull; }
    return h;
}

static bool cache_lookup(uint64_t key, size_t len, Span **spans, uint32_t *count, uint32_t *cap)
{
    bool hit = false;
    SDL_LockSpinlock(&cache_lock);
    for (int i = 0; i < CACHE_SLOTS; ++i) {
        const CacheEntry *e = &cache[i];
        if (!e->spans || e->key != key || e->len != len) continue;
        if (*count + e->count > *cap) {
            while (*count + e->count > *cap) *cap = *cap ? *cap * 2 : 256;
            *spans = SDL_realloc(*spans, sizeof(Span) * (size_t)*cap);
        }
        SDL_memcpy(*spans + *count, e->spans, sizeof(Span) * e->count);
        *count += e->count;
        hit = true;
        break;
    }
    SDL_UnlockSpinlock(&cache_lock);
    return hit;
}

static void cache_store(uint64_t key, size_t len, const Span *spans, uint32_t count)
{
    Span *copy = SDL_malloc(sizeof(Span) * (count ? count : 1));
    if (!copy) return;
    if (count) SDL_memcpy(copy, spans, sizeof(Span) * count);
    SDL_LockSpinlock(&cache_lock);
    CacheEntry *e = &cache[cache_next++ % CACHE_SLOTS];
    Span *old = e->spans;
    *e = (CacheEntry){key, len, copy, count};
    SDL_UnlockSpinlock(&cache_lock);
    SDL_free(old);
}

static void highlight_into(Lang *l, const char *code, size_t len, uint8_t *cls, uint32_t *size,
                           uint16_t *pat, bool inner, int depth);

/* The first word of a fence's info string, in a Markdown tree. */
static Lang *fence_lang(const char *code, TSNode fence)
{
    uint32_t count = ts_node_named_child_count(fence);
    for (uint32_t i = 0; i < count; ++i) {
        TSNode info = ts_node_named_child(fence, i);
        if (SDL_strcmp(ts_node_type(info), "info_string") != 0) continue;
        uint32_t a = ts_node_start_byte(info), b = ts_node_end_byte(info);
        while (a < b && code[a] == ' ') a++;
        uint32_t e = a;
        while (e < b && code[e] != ' ' && code[e] != '{' && code[e] != ',' && code[e] != '\r' && code[e] != '\n') e++;
        return find_lang(code + a, e - a);
    }
    return NULL;
}

/* Runs the injections of `l` over the tree (see Injection). */
static void inject(Lang *l, TSNode root, const char *code, size_t len, uint8_t *cls, uint32_t *size,
                   uint16_t *pat, int depth)
{
    if (!l->injections || depth > 3) return;
    TSTreeCursor cur = ts_tree_cursor_new(root);
    for (;;) {
        TSNode n = ts_tree_cursor_current_node(&cur);
        const char *type = ts_node_type(n);
        bool descend = true;
        for (const Injection *j = l->injections; j->parent; ++j) {
            if (SDL_strcmp(type, j->parent) != 0) continue;
            Lang *sub = SDL_strcmp(j->lang, "@fence") == 0 ? fence_lang(code, n)
                                                         : find_lang(j->lang, SDL_strlen(j->lang));
            if (!sub) continue;
            uint32_t count = ts_node_named_child_count(n);
            for (uint32_t i = 0; i < (j->child ? count : 1); ++i) {
                TSNode c = j->child ? ts_node_named_child(n, i) : n;
                if (j->child && SDL_strcmp(ts_node_type(c), j->child) != 0) continue;
                uint32_t a = ts_node_start_byte(c), b = ts_node_end_byte(c);
                if (b > len) b = (uint32_t)len;
                if (b > a) highlight_into(sub, code + a, b - a, cls + a, size + a, pat + a, true, depth + 1);
            }
            descend = false; /* the injected language covers what is inside */
        }
        if (descend && ts_tree_cursor_goto_first_child(&cur)) continue;
        while (!ts_tree_cursor_goto_next_sibling(&cur)) {
            if (!ts_tree_cursor_goto_parent(&cur)) {
                ts_tree_cursor_delete(&cur);
                return;
            }
        }
    }
}

/* Per byte: class, plus the size and pattern of the capture that set it.
 * Smaller (inner) captures win; on equal size the earlier pattern wins.
 * Injected text (inner) wins over the outer language on equal size too. */
static void highlight_into(Lang *l, const char *code, size_t len, uint8_t *cls, uint32_t *size,
                           uint16_t *pat, bool inner, int depth)
{
    if (l->lexer) {
        uint8_t *own = SDL_calloc(len, 1);
        if (!own) return;
        l->lexer(code, len, own);
        for (size_t k = 0; k < len; ++k) {
            if (own[k] != HL_NONE) { cls[k] = own[k]; size[k] = 1; }
        }
        SDL_free(own);
        return;
    }
    uint8_t *classes = NULL;
    TSQuery *q = get_query(l, &classes);
    if (!q) return;
    /* Injected: an inner capture as big as the outer one wins. */
    if (inner) for (size_t k = 0; k < len; ++k) if (size[k] != UINT32_MAX) size[k]++;
    TSParser *parser = ts_parser_new();
    ts_parser_set_language(parser, l->language());
    TSTree *tree = ts_parser_parse_string(parser, NULL, code, (uint32_t)len);
    ts_parser_delete(parser);
    if (!tree) return;

    TSQueryCursor *cur = ts_query_cursor_new();
    ts_query_cursor_exec(cur, q, ts_tree_root_node(tree));
    TSQueryMatch m;
    while (ts_query_cursor_next_match(cur, &m)) {
        if (!predicates_ok(q, &m, code)) continue;
        for (uint16_t i = 0; i < m.capture_count; ++i) {
            uint8_t c = classes[m.captures[i].index];
            if (c == HL_SKIP) continue;
            uint32_t a = ts_node_start_byte(m.captures[i].node);
            uint32_t b = ts_node_end_byte(m.captures[i].node);
            if (b > len) b = (uint32_t)len;
            uint32_t sz = b - a;
            for (uint32_t k = a; k < b; ++k) {
                if (sz < size[k] || (sz == size[k] && (l->last_wins ? m.pattern_index >= pat[k] : m.pattern_index < pat[k]))) {
                    cls[k] = c;
                    size[k] = sz;
                    pat[k] = m.pattern_index;
                }
            }
        }
    }
    ts_query_cursor_delete(cur);
    inject(l, ts_tree_root_node(tree), code, len, cls, size, pat, depth);
    ts_tree_delete(tree);
}

/* Info strings may carry extra words ("c title=x"); the first names the
 * language. */
static Lang *info_lang(const char *lang, size_t lang_len)
{
    size_t n = 0;
    while (n < lang_len && lang[n] != ' ' && lang[n] != '{' && lang[n] != ',') n++;
    return find_lang(lang, n);
}

int highlight_lang_count(void)
{
    return (int)SDL_arraysize(langs);
}

int highlight_lang_id(const char *lang, size_t lang_len)
{
    const Lang *l = info_lang(lang, lang_len);
    return l ? (int)(l - langs) : -1;
}

void highlight_code(const char *lang, size_t lang_len, const char *code, size_t len,
                    Span **spans, uint32_t *count, uint32_t *cap)
{
    if (len == 0 || len > (1u << 22)) return;
    Lang *l = info_lang(lang, lang_len);
    if (!l) return;

    /* The live preview re-parses the whole document on every edit, but
     * usually only one code block (if any) changed: reuse the others. */
    const uint64_t key = cache_key(l, code, len);
    if (cache_lookup(key, len, spans, count, cap)) return;
    const uint32_t first = *count;

    uint8_t *cls = SDL_calloc(len, 1);
    uint32_t *size = SDL_malloc(len * sizeof(uint32_t));
    uint16_t *pat = SDL_malloc(len * sizeof(uint16_t));
    if (!cls || !size || !pat) {
        SDL_free(cls);
        SDL_free(size);
        SDL_free(pat);
        return;
    }
    for (size_t i = 0; i < len; ++i) { size[i] = UINT32_MAX; pat[i] = UINT16_MAX; }
    highlight_into(l, code, len, cls, size, pat, false, 0);

    /* Runs of the same class become spans. */
    size_t i = 0;
    while (i < len) {
        size_t j = i;
        while (j < len && cls[j] == cls[i]) j++;
        if (cls[i] != HL_NONE) {
            if (*count == *cap) {
                *cap = *cap ? *cap * 2 : 256;
                *spans = SDL_realloc(*spans, sizeof(Span) * (size_t)*cap);
            }
            Span *s = &(*spans)[(*count)++];
            SDL_zerop(s);
            s->start = (uint32_t)i;
            s->len = (uint32_t)(j - i);
            s->color = cls[i];
        }
        i = j;
    }
    SDL_free(cls);
    SDL_free(size);
    SDL_free(pat);
    cache_store(key, len, *spans + first, *count - first);
}

/* ------------------------------------------------------------ gherkin -- */

static bool word_at(const char *t, size_t n, const char *w)
{
    size_t k = SDL_strlen(w);
    return n >= k && SDL_strncmp(t, w, k) == 0;
}

/* Gherkin (Cucumber .feature files): keywords at the start of lines,
 * Given / When / Then steps, @tags, # comments, "strings", <parameters>,
 * numbers, | table | pipes and """ doc strings. English keywords only. */
static void lex_gherkin(const char *code, size_t len, uint8_t *cls)
{
    static const char *const sections[] = {
        "Scenario Outline:", "Scenario Template:", "Feature:", "Background:", "Scenario:", "Example:",
        "Examples:", "Scenarios:", "Rule:", "Ability:", "Business Need:",
    };
    uint8_t step = HL_KEYWORD; /* And / But take the colour of the step before */
    bool doc_string = false;
    size_t i = 0;
    while (i < len) {
        size_t end = i;
        while (end < len && code[end] != '\n') end++;
        size_t p = i;
        while (p < end && (code[p] == ' ' || code[p] == '\t')) p++;
        const char *t = code + p;
        const size_t n = end - p;
        if (word_at(t, n, "\"\"\"") || word_at(t, n, "```")) {
            for (size_t k = p; k < end; ++k) cls[k] = HL_STRING;
            doc_string = !doc_string;
        } else if (doc_string) {
            for (size_t k = p; k < end; ++k) cls[k] = HL_STRING;
        } else if (n && t[0] == '#') {
            for (size_t k = p; k < end; ++k) cls[k] = HL_COMMENT;
        } else {
            size_t kw = 0;
            for (size_t s = 0; s < SDL_arraysize(sections) && !kw; ++s)
                if (word_at(t, n, sections[s])) kw = SDL_strlen(sections[s]);
            uint8_t kc = HL_KEYWORD;
            if (!kw) {
                static const struct { const char *w; uint8_t c; } steps[] = {
                    {"Given ", HL_KEYWORD}, {"When ", HL_FUNCTION}, {"Then ", HL_TYPE},
                    {"And ", 0}, {"But ", 0}, {"* ", 0},
                };
                for (size_t s = 0; s < SDL_arraysize(steps) && !kw; ++s) {
                    if (!word_at(t, n, steps[s].w)) continue;
                    kw = SDL_strlen(steps[s].w) - 1;
                    if (steps[s].c) step = steps[s].c;
                    kc = step;
                }
            }
            for (size_t k = 0; k < kw; ++k) cls[p + k] = kc;
            for (size_t k = p + kw; k < end; ++k) {
                const char c = code[k];
                if (c == '@' && (k == p || code[k - 1] == ' ')) {
                    while (k < end && code[k] != ' ') cls[k++] = HL_TYPE;
                } else if (c == '"') {
                    size_t q = k + 1;
                    while (q < end && code[q] != '"') q++;
                    for (size_t r = k; r <= q && r < end; ++r) cls[r] = HL_STRING;
                    k = q;
                } else if (c == '<') {
                    size_t q = k + 1;
                    while (q < end && code[q] != '>' && code[q] != ' ') q++;
                    if (q < end && code[q] == '>') {
                        for (size_t r = k; r <= q; ++r) cls[r] = HL_PARAMETER;
                        k = q;
                    }
                } else if (c == '|') {
                    cls[k] = HL_PUNCTUATION;
                } else if (SDL_isdigit((unsigned char)c) && (k == 0 || !SDL_isalnum((unsigned char)code[k - 1]))) {
                    while (k < end && (SDL_isdigit((unsigned char)code[k]) || code[k] == '.')) cls[k++] = HL_NUMBER;
                    k--;
                }
            }
        }
        i = end + 1;
    }
}

/* ------------------------------------------------- code highlighting -- */

/* Syntax highlighting of fenced code (spans with colour classes). Most of
 * the time goes into compiling each language's highlight query once (35 ms
 * for C#), so the languages run in parallel: one job per language, each
 * with its own span list, merged in block order at the end.
 *
 * A batch owns a copy of the code it highlights, so it can run after the
 * document has been handed to the main thread (and even after the main
 * thread has freed it): the loader shows the page first and colours the
 * code a moment later. */
typedef struct HlBlock {
    int block;             /* index in doc->blocks */
    uint32_t lang, lang_len, code, code_len; /* offsets into the batch's text */
    int16_t job;
    uint32_t span_first, span_count; /* in its job's span list */
} HlBlock;

typedef struct HlJob {
    HighlightBatch *batch;
    int16_t self;
    Span *spans;
    uint32_t count, cap;
} HlJob;

struct HighlightBatch {
    SDL_AtomicInt refs, done;
    char *text;
    HlBlock *blocks;
    int block_count;
    HlJob *jobs;
    int job_count;
    SDL_AtomicInt next; /* job pool */
};

static void highlight_job(HlJob *j)
{
    HighlightBatch *b = j->batch;
    for (int i = 0; i < b->block_count; ++i) {
        HlBlock *hb = &b->blocks[i];
        if (hb->job != j->self) continue;
        hb->span_first = j->count;
        highlight_code(b->text + hb->lang, hb->lang_len, b->text + hb->code, hb->code_len,
                       &j->spans, &j->count, &j->cap);
        hb->span_count = j->count - hb->span_first;
        TIMING_MARK("highlight %.*s block (%u bytes)", (int)hb->lang_len, b->text + hb->lang,
                    hb->code_len);
    }
}

static void run_highlight_jobs(HighlightBatch *b)
{
    for (;;) {
        int k = SDL_AddAtomicInt(&b->next, 1);
        if (k >= b->job_count) break;
        highlight_job(&b->jobs[k]);
    }
}

static int SDLCALL highlight_worker(void *arg)
{
    TIMING_THREAD("hl");
    run_highlight_jobs(arg);
    return 0;
}

HighlightBatch *highlight_batch_new(const Document *doc)
{
    /* One job per language the document's code blocks use, however many;
     * aliases ("cs", "csharp") share one, so its query compiles once.
     * Blocks in languages without highlighting ("math", "mermaid") get none. */
    int count = 0;
    size_t bytes = 0;
    for (int i = 0; i < doc->block_count; ++i) {
        const Block *b = &doc->blocks[i];
        if (b->kind != BLOCK_CODE || !b->lang_len) continue;
        if (highlight_lang_id(document_str(doc, b->lang), b->lang_len) < 0) continue;
        count++;
        bytes += (size_t)b->lang_len + b->text_len + 2;
    }
    if (count == 0) return NULL;

    const int nlang = highlight_lang_count();
    HighlightBatch *hb = SDL_calloc(1, sizeof(HighlightBatch));
    int16_t *job_of = SDL_malloc(sizeof(int16_t) * (size_t)nlang);
    if (hb) {
        hb->text = SDL_malloc(bytes);
        hb->blocks = SDL_calloc((size_t)count, sizeof(HlBlock));
        hb->jobs = SDL_calloc((size_t)nlang, sizeof(HlJob));
    }
    if (!hb || !job_of || !hb->text || !hb->blocks || !hb->jobs) {
        SDL_free(job_of);
        if (hb) { SDL_free(hb->text); SDL_free(hb->blocks); SDL_free(hb->jobs); SDL_free(hb); }
        return NULL;
    }
    SDL_SetAtomicInt(&hb->refs, 1);
    for (int k = 0; k < nlang; ++k) job_of[k] = -1;
    size_t at = 0;
    for (int i = 0; i < doc->block_count; ++i) {
        const Block *b = &doc->blocks[i];
        if (b->kind != BLOCK_CODE || !b->lang_len) continue;
        const int id = highlight_lang_id(document_str(doc, b->lang), b->lang_len);
        if (id < 0) continue;
        if (job_of[id] < 0) {
            hb->jobs[hb->job_count] = (HlJob){hb, (int16_t)hb->job_count, NULL, 0, 0};
            job_of[id] = (int16_t)hb->job_count++;
        }
        HlBlock *x = &hb->blocks[hb->block_count++];
        x->block = i;
        x->job = job_of[id];
        x->lang = (uint32_t)at;
        x->lang_len = b->lang_len;
        SDL_memcpy(hb->text + at, document_str(doc, b->lang), b->lang_len);
        at += b->lang_len;
        hb->text[at++] = '\0';
        x->code = (uint32_t)at;
        x->code_len = b->text_len;
        SDL_memcpy(hb->text + at, document_str(doc, b->text), b->text_len);
        at += b->text_len;
        hb->text[at++] = '\0';
    }
    SDL_free(job_of);
    return hb;
}

void highlight_batch_run(HighlightBatch *b)
{
    if (!b || SDL_GetAtomicInt(&b->done)) return;
    /* A few workers take languages from the list until it is empty; the
     * calling thread is one of them. Not one thread per language: on a busy
     * start that would crowd out the font and main threads. */
    SDL_Thread *threads[64];
    /* Main, font and unpack threads are busy too at this point. */
    int extra = SDL_clamp(SDL_GetNumLogicalCPUCores() - 3, 0, b->job_count - 1);
    extra = SDL_min(extra, (int)SDL_arraysize(threads));
    for (int k = 0; k < extra; ++k) threads[k] = SDL_CreateThread(highlight_worker, "mdv-highlight", b);
    TIMING_MARK("start highlighting (%d languages, %d threads)", b->job_count, extra + 1);
    run_highlight_jobs(b);
    for (int k = 0; k < extra; ++k) {
        if (threads[k]) SDL_WaitThread(threads[k], NULL);
    }
    TIMING_MARK("wait for highlighting");
    SDL_SetAtomicInt(&b->done, 1);
}

bool highlight_batch_done(HighlightBatch *b)
{
    return b && SDL_GetAtomicInt(&b->done);
}

void highlight_batch_apply(HighlightBatch *b, Document *doc)
{
    if (!highlight_batch_done(b)) return;
    /* Every block's spans move to the end of doc->spans; its old ones (none,
     * or front matter links, which autolink adds again) are left unused. */
    for (int i = 0; i < b->block_count; ++i) {
        const HlBlock *x = &b->blocks[i];
        if (x->block >= doc->block_count) continue;
        Block *blk = &doc->blocks[x->block];
        const HlJob *j = &b->jobs[x->job];
        blk->span_first = doc->span_count;
        blk->span_count = 0;
        for (uint32_t s = 0; s < x->span_count; ++s) {
            GROW(doc->spans, doc->span_count, doc->span_cap, 256);
            doc->spans[doc->span_count++] = j->spans[x->span_first + s];
            blk->span_count++;
        }
    }
}

HighlightBatch *highlight_batch_retain(HighlightBatch *b)
{
    if (b) SDL_AddAtomicInt(&b->refs, 1);
    return b;
}

void highlight_batch_release(HighlightBatch *b)
{
    if (!b || SDL_AddAtomicInt(&b->refs, -1) != 1) return;
    for (int k = 0; k < b->job_count; ++k) SDL_free(b->jobs[k].spans);
    SDL_free(b->jobs);
    SDL_free(b->blocks);
    SDL_free(b->text);
    SDL_free(b);
}

void highlight_document(Document *doc)
{
    HighlightBatch *b = highlight_batch_new(doc);
    if (!b) return;
    highlight_batch_run(b);
    highlight_batch_apply(b, doc);
    highlight_batch_release(b);
}

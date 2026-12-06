// shader_lex.c: the lexer of the bmf shader language (task 3-01) and the diagnostic writer.
// Tokens are produced on demand into a 3-token lookahead ring (shader_peek), so nothing is
// stored per token and an early error stops the scan. Every read checks `at < length`: the source
// is not NUL-terminated and may end at a guard page (tests).

#include "shader.h"

// ---------------------------------------------------------------- diagnostics
void bmf_shader_error_at(bmf_shader_diag* diag, bmf_shader_error error, i32 line, i32 column, const char* fmt, ...) {
    if (diag->error != BMF_SHADER_OK) return;   // the first error wins
    char message[400];
    __builtin_va_list args;
    __builtin_va_start(args, fmt);
    bmf_fmt_va(message, (i32)sizeof message, fmt, args);
    __builtin_va_end(args);
    diag->error = error;
    diag->line = line;
    diag->column = column;
    bmf_fmt_buf(diag->text, (i32)sizeof diag->text, "%s:%i:%i: error: %s [%s]", diag->path ? diag->path : "<source>", line, column, message,
                BMF_SHADER_ERROR_NAMES[error]);
}

// ---------------------------------------------------------------- tokens
typedef enum shader_tok {
    TOK_EOF = 0, TOK_IDENT, TOK_INT, TOK_FLOAT, TOK_TYPE,
    // keywords
    TOK_STRUCT, TOK_CONST, TOK_UNIFORM, TOK_TEXTURE2D, TOK_SAMPLER, TOK_VERTEX, TOK_FRAGMENT, TOK_FLAT,
    TOK_IF, TOK_ELSE, TOK_FOR, TOK_RETURN, TOK_TRUE, TOK_FALSE,
    // punctuation
    TOK_LPAREN, TOK_RPAREN, TOK_LBRACE, TOK_RBRACE, TOK_LBRACKET, TOK_RBRACKET, TOK_SEMI, TOK_COMMA, TOK_DOT, TOK_COLON, TOK_QUESTION,
    TOK_PLUS, TOK_MINUS, TOK_STAR, TOK_SLASH, TOK_PERCENT, TOK_AMP, TOK_PIPE, TOK_CARET, TOK_TILDE, TOK_BANG,
    TOK_LT, TOK_GT, TOK_LE, TOK_GE, TOK_EQ, TOK_NE, TOK_AND, TOK_OR, TOK_SHL, TOK_SHR, TOK_INC, TOK_DEC,
    TOK_ASSIGN, TOK_ADD_ASSIGN, TOK_SUB_ASSIGN, TOK_MUL_ASSIGN, TOK_DIV_ASSIGN, TOK_MOD_ASSIGN,
    TOK_AND_ASSIGN, TOK_OR_ASSIGN, TOK_XOR_ASSIGN, TOK_SHL_ASSIGN, TOK_SHR_ASSIGN,
    TOK_COUNT,
} shader_tok;

// How a token kind is named in "expected X, found Y" messages.
static const char* const SHADER_TOKEN_TEXT[TOK_COUNT] = {
    "end of file", "identifier", "integer literal", "float literal", "type name",
    "'struct'", "'const'", "'uniform'", "'texture2d'", "'sampler'", "'vertex'", "'fragment'", "'flat'",
    "'if'", "'else'", "'for'", "'return'", "'true'", "'false'",
    "'('", "')'", "'{'", "'}'", "'['", "']'", "';'", "','", "'.'", "':'", "'?'",
    "'+'", "'-'", "'*'", "'/'", "'%'", "'&'", "'|'", "'^'", "'~'", "'!'",
    "'<'", "'>'", "'<='", "'>='", "'=='", "'!='", "'&&'", "'||'", "'<<'", "'>>'", "'++'", "'--'",
    "'='", "'+='", "'-='", "'*='", "'/='", "'%='", "'&='", "'|='", "'^='", "'<<='", "'>>='",
};

typedef struct shader_token {
    u8 kind;                 // shader_tok
    u8 is_unsigned;          // TOK_INT with a `u` suffix
    bmf_shader_type type;    // TOK_TYPE
    i32 line, column;
    bmf_str text;
    u64 int_value;           // TOK_INT (at most 0xFFFFFFFF)
    f32 float_value;         // TOK_FLOAT
} shader_token;

typedef struct shader_lexer {
    const u8* source;
    i32 length;
    i32 at;
    i32 line;
    i32 line_start;          // offset of the current line's first byte
    shader_token ring[3];    // lookahead: ring[(first + k) % 3] is token k
    i32 ring_first;
    i32 ring_count;
    bmf_shader_diag* diag;
} shader_lexer;

static const struct { const char* word; u8 kind; } SHADER_KEYWORDS[] = {
    { "struct", TOK_STRUCT }, { "const", TOK_CONST }, { "uniform", TOK_UNIFORM }, { "texture2d", TOK_TEXTURE2D },
    { "sampler", TOK_SAMPLER }, { "vertex", TOK_VERTEX }, { "fragment", TOK_FRAGMENT }, { "flat", TOK_FLAT },
    { "if", TOK_IF }, { "else", TOK_ELSE }, { "for", TOK_FOR }, { "return", TOK_RETURN }, { "true", TOK_TRUE }, { "false", TOK_FALSE },
};

// Words of HLSL, WGSL or C that the language does not have, with what to write instead.
static const struct { const char* word; const char* hint; } SHADER_RESERVED[] = {
    { "static", "a global 'const' is already static" },
    { "cbuffer", "declare 'uniform(N) name { members };'" },
    { "tbuffer", "declare 'uniform(N) name { members };'" },
    { "Texture2D", "declare 'texture2d(N) name;'" },
    { "SamplerState", "declare 'sampler(N) name;'" },
    { "register", "the slot is part of the declaration: uniform(N), texture2d(N), sampler(N)" },
    { "packoffset", "uniform members are laid out in order with natural alignment (shaders/README.md)" },
    { "nointerpolation", "write 'flat'" },
    { "linear", "varyings are interpolated unless 'flat'" },
    { "noperspective", "varyings are interpolated unless 'flat'" },
    { "centroid", "varyings are interpolated unless 'flat'" },
    { "while", "loops are 'for' with constant bounds" },
    { "do", "loops are 'for' with constant bounds" },
    { "break", "a 'for' runs its whole constant trip count" },
    { "continue", "a 'for' runs its whole constant trip count; use if" },
    { "switch", "use if / else" },
    { "case", "use if / else" },
    { "default", "use if / else" },
    { "goto", "use if / else" },
    { "discard", "not supported yet" },
    { "void", "every function returns a value" },
    { "in", "parameters are passed by value" },
    { "out", "parameters are passed by value; return a struct" },
    { "inout", "parameters are passed by value; return a struct" },
    { "half", "32-bit types only: write 'float'" },
    { "double", "32-bit types only: write 'float'" },
    { "min16float", "32-bit types only: write 'float'" },
    { "unsigned", "write 'uint'" },
    { "signed", "write 'int'" },
    { "matrix", "no matrices yet" },
    { "vector", "write 'float2', 'float3' or 'float4'" },
    { "typedef", "not supported" },
    { "enum", "use 'const uint'" },
    { "sizeof", "not supported" },
    { "let", "declare variables with their type: 'float x = ...;'" },
    { "var", "declare variables with their type: 'float x = ...;'" },
    { "fn", "declare functions C-style: 'float f(float x) { ... }'" },
    { "vec2", "write 'float2'" },
    { "vec3", "write 'float3'" },
    { "vec4", "write 'float4'" },
};

// Character classes, one table lookup per byte (the lexer's inner loops run on every byte).
enum { SHADER_CHAR_IDENT_START = 1, SHADER_CHAR_DIGIT = 2, SHADER_CHAR_HEX = 4, SHADER_CHAR_SPACE = 8 };
static u8 shader_char_class[256];

// Every word the lexer classifies (keywords, the 16 type names, reserved words) in one
// open-addressing table keyed by an FNV-1a hash of its bytes: one probe and one compare per
// identifier instead of a scan of 70 words (measured: the scans were half of the lexer's time in
// the -O0 test build, where the fuzz loop runs).
enum { SHADER_WORD_TABLE = 256, SHADER_WORD_RESERVED = 255 };
typedef struct shader_word {
    bmf_str text;
    u8 kind;                 // a shader_tok, or SHADER_WORD_RESERVED
    bmf_shader_type type;    // TOK_TYPE
    const char* hint;        // SHADER_WORD_RESERVED
} shader_word;
static shader_word shader_words[SHADER_WORD_TABLE];   // slot by hash; text.len 0 = empty

static u32 shader_word_hash(const u8* p, i32 n) {
    u32 h = 2166136261u;
    for (i32 i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

static void shader_word_add(const char* text, u8 kind, bmf_shader_type type, const char* hint) {
    bmf_str word = bmf_str_from_cstr(text);
    u32 slot = shader_word_hash(word.ptr, word.len) % SHADER_WORD_TABLE;
    while (shader_words[slot].text.len) slot = (slot + 1) % SHADER_WORD_TABLE;   // 70 words in 256 slots
    shader_words[slot].text = word;
    shader_words[slot].kind = kind;
    shader_words[slot].type = type;
    shader_words[slot].hint = hint;
}

static const shader_word* shader_word_find(bmf_str text, u32 hash) {
    for (u32 slot = hash % SHADER_WORD_TABLE;; slot = (slot + 1) % SHADER_WORD_TABLE) {
        const shader_word* w = &shader_words[slot];
        if (!w->text.len) return 0;
        if (w->text.len == text.len && bmf_memcmp(w->text.ptr, text.ptr, text.len) == 0) return w;
    }
}

static void shader_char_class_init(void) {
    if (shader_char_class['a']) return;
    bmf_shader_type none = { 0, 0, 0 };
    for (i32 k = 0; k < (i32)(sizeof SHADER_KEYWORDS / sizeof SHADER_KEYWORDS[0]); k++) shader_word_add(SHADER_KEYWORDS[k].word, SHADER_KEYWORDS[k].kind, none, 0);
    for (i32 k = 0; k < (i32)(sizeof SHADER_RESERVED / sizeof SHADER_RESERVED[0]); k++) shader_word_add(SHADER_RESERVED[k].word, SHADER_WORD_RESERVED, none, SHADER_RESERVED[k].hint);
    static const char* const types[16] = { "bool", "bool2", "bool3", "bool4", "int", "int2", "int3", "int4", "uint", "uint2", "uint3", "uint4", "float", "float2", "float3", "float4" };
    for (i32 k = 0; k < 16; k++) {
        bmf_shader_type type = { (u8)(BMF_SHADER_BASE_BOOL + k / 4), (u8)(k % 4 + 1), 0 };
        shader_word_add(types[k], TOK_TYPE, type, 0);
    }
    for (i32 c = 0; c < 256; c++) {
        u8 k = 0;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_') k |= SHADER_CHAR_IDENT_START;
        if (c >= '0' && c <= '9') k |= SHADER_CHAR_DIGIT | SHADER_CHAR_HEX;
        if ((c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')) k |= SHADER_CHAR_HEX;
        if (c == ' ' || c == '\t' || c == '\r') k |= SHADER_CHAR_SPACE;
        shader_char_class[c] = k;
    }
}

static b32 shader_is_ident_start(u8 c) { return (shader_char_class[c] & SHADER_CHAR_IDENT_START) != 0; }
static b32 shader_is_digit(u8 c) { return (shader_char_class[c] & SHADER_CHAR_DIGIT) != 0; }
static b32 shader_is_hex_digit(u8 c) { return (shader_char_class[c] & SHADER_CHAR_HEX) != 0; }

// A builtin type name: bool, int, uint, float, each optionally followed by 2, 3 or 4.
static b32 shader_builtin_type(bmf_str text, bmf_shader_type* type) {
    static const struct { const char* name; u8 base; } bases[4] = {
        { "bool", BMF_SHADER_BASE_BOOL }, { "int", BMF_SHADER_BASE_INT }, { "uint", BMF_SHADER_BASE_UINT }, { "float", BMF_SHADER_BASE_FLOAT },
    };
    for (i32 b = 0; b < 4; b++) {
        i32 n = bmf_cstr_len(bases[b].name);
        if (text.len < n || text.len > n + 1 || bmf_memcmp(text.ptr, bases[b].name, n) != 0) continue;
        u8 width = 1;
        if (text.len == n + 1) {
            if (text.ptr[n] < '2' || text.ptr[n] > '4') return 0;
            width = (u8)(text.ptr[n] - '0');
        }
        type->base = bases[b].base;
        type->width = width;
        type->struct_index = 0;
        return 1;
    }
    return 0;
}

// Scans one token at lx->at into *t. On an error the diag is filled and *t is TOK_EOF.
static void shader_lex_scan(shader_lexer* lx, shader_token* t) {
    const u8* s = lx->source;
    i32 n = lx->length;
    // Whitespace and comments.
    for (;;) {
        if (lx->at >= n) break;
        u8 c = s[lx->at];
        if (c == '\n') { lx->at++; lx->line++; lx->line_start = lx->at; continue; }
        if (shader_char_class[c] & SHADER_CHAR_SPACE) { lx->at++; continue; }
        if (c == '/' && lx->at + 1 < n && s[lx->at + 1] == '/') {
            while (lx->at < n && s[lx->at] != '\n') lx->at++;
            continue;
        }
        if (c == '/' && lx->at + 1 < n && s[lx->at + 1] == '*') {
            i32 start_line = lx->line, start_column = lx->at - lx->line_start + 1;
            lx->at += 2;
            b32 closed = 0;
            while (lx->at < n) {
                if (s[lx->at] == '*' && lx->at + 1 < n && s[lx->at + 1] == '/') { lx->at += 2; closed = 1; break; }
                if (s[lx->at] == '\n') { lx->line++; lx->line_start = lx->at + 1; }
                lx->at++;
            }
            if (!closed) {
                bmf_shader_error_at(lx->diag, BMF_SHADER_ERROR_LEX, start_line, start_column, "unterminated /* comment");
                bmf_memset(t, 0, sizeof *t);
                t->line = start_line;
                t->column = start_column;
                return;
            }
            continue;
        }
        break;
    }
    bmf_memset(t, 0, sizeof *t);
    t->line = lx->line;
    t->column = lx->at - lx->line_start + 1;
    if (lx->at >= n) { t->kind = TOK_EOF; return; }
    i32 start = lx->at;
    u8 c = s[start];

    // Identifiers, keywords, types.
    if (shader_is_ident_start(c)) {
        u32 hash = 2166136261u;   // shader_word_hash, computed while scanning
        while (lx->at < n && (shader_char_class[s[lx->at]] & (SHADER_CHAR_IDENT_START | SHADER_CHAR_DIGIT))) hash = (hash ^ s[lx->at++]) * 16777619u;
        t->text = bmf_str_make(s + start, lx->at - start);
        if (t->text.len > BMF_SHADER_MAX_IDENT) {
            bmf_shader_error_at(lx->diag, BMF_SHADER_ERROR_LEX, t->line, t->column, "identifier longer than %i bytes", (i32)BMF_SHADER_MAX_IDENT);
            t->kind = TOK_EOF;
            return;
        }
        const shader_word* word = shader_word_find(t->text, hash);
        if (word && word->kind == SHADER_WORD_RESERVED) {
            bmf_shader_error_at(lx->diag, BMF_SHADER_ERROR_RESERVED, t->line, t->column, "'%S' is not part of the language: %s", t->text, word->hint);
            t->kind = TOK_EOF;
            return;
        }
        if (word) {
            t->kind = word->kind;
            t->type = word->type;
            return;
        }
        // floatNxM, intNxM, ...: matrices.
        if (t->text.len >= 6 && t->text.ptr[t->text.len - 2] == 'x' && shader_is_digit(t->text.ptr[t->text.len - 1]) && shader_is_digit(t->text.ptr[t->text.len - 3])) {
            bmf_shader_type ignored;
            if (shader_builtin_type(bmf_str_make(t->text.ptr, t->text.len - 2), &ignored)) {
                bmf_shader_error_at(lx->diag, BMF_SHADER_ERROR_RESERVED, t->line, t->column, "'%S' is not part of the language: no matrices yet", t->text);
                t->kind = TOK_EOF;
                return;
            }
        }
        t->kind = TOK_IDENT;
        return;
    }

    // Numbers.
    if (shader_is_digit(c) || (c == '.' && start + 1 < n && shader_is_digit(s[start + 1]))) {
        b32 is_float = 0;
        b32 bad = 0;
        const char* problem = "";
        if (c == '0' && start + 1 < n && (s[start + 1] == 'x' || s[start + 1] == 'X')) {
            lx->at += 2;
            u64 value = 0;
            i32 digits = 0;
            while (lx->at < n && shader_is_hex_digit(s[lx->at])) {
                u8 d = s[lx->at];
                u32 v = shader_is_digit(d) ? (u32)(d - '0') : (u32)((d | 0x20) - 'a' + 10);
                if (value <= 0xFFFFFFFFull) value = value * 16 + v;
                digits++;
                lx->at++;
            }
            if (digits == 0) { bad = 1; problem = "hexadecimal literal without digits"; }
            else if (value > 0xFFFFFFFFull) { bad = 1; problem = "integer literal larger than 0xFFFFFFFF"; }
            t->int_value = value;
        } else {
            while (lx->at < n && shader_is_digit(s[lx->at])) lx->at++;
            if (lx->at < n && s[lx->at] == '.') {
                is_float = 1;
                lx->at++;
                while (lx->at < n && shader_is_digit(s[lx->at])) lx->at++;
            }
            if (lx->at < n && (s[lx->at] == 'e' || s[lx->at] == 'E')) {
                is_float = 1;
                lx->at++;
                if (lx->at < n && (s[lx->at] == '+' || s[lx->at] == '-')) lx->at++;
                i32 exponent_digits = 0;
                while (lx->at < n && shader_is_digit(s[lx->at])) { lx->at++; exponent_digits++; }
                if (exponent_digits == 0) { bad = 1; problem = "exponent without digits"; }
            }
            if (!bad && !is_float) {
                if (s[start] == '0' && lx->at - start > 1) { bad = 1; problem = "leading zero (no octal literals)"; }
                u64 value = 0;
                for (i32 i = start; i < lx->at && !bad; i++) {
                    value = value * 10 + (u64)(s[i] - '0');
                    if (value > 0xFFFFFFFFull) { bad = 1; problem = "integer literal larger than 4294967295"; }
                }
                t->int_value = value;
            }
        }
        if (!bad && !is_float && lx->at < n && s[lx->at] == 'u') { lx->at++; t->is_unsigned = 1; }
        if (!bad && lx->at < n && (shader_char_class[s[lx->at]] & (SHADER_CHAR_IDENT_START | SHADER_CHAR_DIGIT))) {
            i32 suffix_start = lx->at;
            while (lx->at < n && (shader_char_class[s[lx->at]] & (SHADER_CHAR_IDENT_START | SHADER_CHAR_DIGIT))) lx->at++;
            bad = 1;
            problem = is_float && s[suffix_start] == 'f' && lx->at - suffix_start == 1 ? "float literals take no 'f' suffix (they are 32-bit)" : "invalid suffix";
        }
        t->text = bmf_str_make(s + start, lx->at - start);
        if (!bad && is_float) {
            f32 value = 0.0f;
            if (bmf_parse_f32(t->text, &value) != BMF_OK) { bad = 1; problem = "float literal out of range"; }
            t->float_value = value;
        }
        if (bad) {
            bmf_shader_error_at(lx->diag, BMF_SHADER_ERROR_LEX, t->line, t->column, "invalid number '%S': %s", t->text, problem);
            t->kind = TOK_EOF;
            return;
        }
        t->kind = is_float ? TOK_FLOAT : TOK_INT;
        return;
    }

    // Punctuation: the longest match, by the first byte.
    u8 c1 = start + 1 < n ? s[start + 1] : 0;
    u8 c2 = start + 2 < n ? s[start + 2] : 0;
    u8 kind = TOK_EOF;
    i32 len = 1;
    switch (c) {
    case '(': kind = TOK_LPAREN; break;
    case ')': kind = TOK_RPAREN; break;
    case '{': kind = TOK_LBRACE; break;
    case '}': kind = TOK_RBRACE; break;
    case '[': kind = TOK_LBRACKET; break;
    case ']': kind = TOK_RBRACKET; break;
    case ';': kind = TOK_SEMI; break;
    case ',': kind = TOK_COMMA; break;
    case '.': kind = TOK_DOT; break;
    case ':': kind = TOK_COLON; break;
    case '?': kind = TOK_QUESTION; break;
    case '~': kind = TOK_TILDE; break;
    case '+': kind = c1 == '+' ? TOK_INC : c1 == '=' ? TOK_ADD_ASSIGN : TOK_PLUS; len = c1 == '+' || c1 == '=' ? 2 : 1; break;
    case '-': kind = c1 == '-' ? TOK_DEC : c1 == '=' ? TOK_SUB_ASSIGN : TOK_MINUS; len = c1 == '-' || c1 == '=' ? 2 : 1; break;
    case '*': kind = c1 == '=' ? TOK_MUL_ASSIGN : TOK_STAR; len = c1 == '=' ? 2 : 1; break;
    case '/': kind = c1 == '=' ? TOK_DIV_ASSIGN : TOK_SLASH; len = c1 == '=' ? 2 : 1; break;
    case '%': kind = c1 == '=' ? TOK_MOD_ASSIGN : TOK_PERCENT; len = c1 == '=' ? 2 : 1; break;
    case '^': kind = c1 == '=' ? TOK_XOR_ASSIGN : TOK_CARET; len = c1 == '=' ? 2 : 1; break;
    case '!': kind = c1 == '=' ? TOK_NE : TOK_BANG; len = c1 == '=' ? 2 : 1; break;
    case '=': kind = c1 == '=' ? TOK_EQ : TOK_ASSIGN; len = c1 == '=' ? 2 : 1; break;
    case '&': kind = c1 == '&' ? TOK_AND : c1 == '=' ? TOK_AND_ASSIGN : TOK_AMP; len = c1 == '&' || c1 == '=' ? 2 : 1; break;
    case '|': kind = c1 == '|' ? TOK_OR : c1 == '=' ? TOK_OR_ASSIGN : TOK_PIPE; len = c1 == '|' || c1 == '=' ? 2 : 1; break;
    case '<':
        if (c1 == '<') { kind = c2 == '=' ? TOK_SHL_ASSIGN : TOK_SHL; len = c2 == '=' ? 3 : 2; }
        else if (c1 == '=') { kind = TOK_LE; len = 2; }
        else kind = TOK_LT;
        break;
    case '>':
        if (c1 == '>') { kind = c2 == '=' ? TOK_SHR_ASSIGN : TOK_SHR; len = c2 == '=' ? 3 : 2; }
        else if (c1 == '=') { kind = TOK_GE; len = 2; }
        else kind = TOK_GT;
        break;
    default: break;
    }
    if (kind != TOK_EOF) {
        lx->at += len;
        t->kind = kind;
        t->text = bmf_str_make(s + start, len);
        return;
    }
    if (c == '#') bmf_shader_error_at(lx->diag, BMF_SHADER_ERROR_LEX, t->line, t->column, "no preprocessor: one file per shader, constants are 'const'");
    else if (c >= 0x21 && c < 0x7F) bmf_shader_error_at(lx->diag, BMF_SHADER_ERROR_LEX, t->line, t->column, "unexpected character '%c'", (int)c);
    else bmf_shader_error_at(lx->diag, BMF_SHADER_ERROR_LEX, t->line, t->column, "unexpected byte 0x%02x (sources are ASCII outside comments)", (u32)c);
    t->kind = TOK_EOF;
}

static void shader_lex_init(shader_lexer* lx, const u8* source, i32 length, bmf_shader_diag* diag) {
    shader_char_class_init();
    bmf_memset(lx, 0, sizeof *lx);
    lx->source = source;
    lx->length = length;
    lx->line = 1;
    lx->diag = diag;
}

// Token k (0..2) ahead. After an error every token is TOK_EOF at the error's position.
static const shader_token* shader_peek(shader_lexer* lx, i32 k) {
    while (lx->ring_count <= k) {
        shader_token* t = &lx->ring[(lx->ring_first + lx->ring_count) % 3];
        if (lx->diag->error != BMF_SHADER_OK) {
            bmf_memset(t, 0, sizeof *t);
            t->line = lx->diag->line;
            t->column = lx->diag->column;
        } else {
            shader_lex_scan(lx, t);
        }
        lx->ring_count++;
    }
    shader_token* t = &lx->ring[(lx->ring_first + k) % 3];
    if (lx->diag->error != BMF_SHADER_OK) t->kind = TOK_EOF;   // an error in a later token ends the stream here too
    return t;
}

// Consumes token 0 and returns a copy of it.
static shader_token shader_next(shader_lexer* lx) {
    shader_token t = *shader_peek(lx, 0);
    lx->ring_first = (lx->ring_first + 1) % 3;
    lx->ring_count--;
    return t;
}

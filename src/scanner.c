// code-gauge-allow-file fileNcss -- tree-sitter compiles src/scanner.c as a single external scanner unit
#include "tree_sitter/alloc.h"
#include "tree_sitter/parser.h"

#include <string.h>
#include <wctype.h>

enum TokenType {
    STRING_CONTENT,
    STRING_CLOSE,
    RAW_STRING_LITERAL_START,
    RAW_STRING_LITERAL_CONTENT,
    RAW_STRING_LITERAL_END,
    TRAILING_DOT_FLOAT_LITERAL,
    BLOCK_OUTER_DOC_MARKER,
    BLOCK_INNER_DOC_MARKER,
    BLOCK_COMMENT_CONTENT,
    LINE_DOC_CONTENT,
    RANGE_UNARY_ENDPOINT_START,
    ERROR_SENTINEL,
    FOREIGN_DECLARATION_CONTEXT,
    FOREIGN_DECLARATION_START,
    MACRO_METAVARIABLE_NAME,
    LITERAL_SUFFIX_START,
    FRONTMATTER_START,
    FRONTMATTER_HEADER_END,
    FRONTMATTER_CONTENT,
    FRONTMATTER_END,
    FRONTMATTER_CONTEXT,
    ORDINARY_LINE_COMMENT,
    MACRO_DOC_SEPARATOR,
    MISPLACED_LIFETIME_DOC_COMMENT,
    EXTRA_LINE_DOC_COMMENT_START,
    OUTER_LINE_COMMENT_START,
    ORDINARY_BLOCK_COMMENT_START,
    OUTER_BLOCK_COMMENT_START,
    LINE_OUTER_DOC_MARKER,
    LINE_INNER_DOC_MARKER,
    ORPHAN_LINE_DOC_COMMENT_START,
    ORPHAN_BLOCK_DOC_COMMENT_START,
    ORPHAN_DOC_MISSING_OWNER,
    TRAILING_TYPE_BOUND_PLUS,
    SHEBANG,
    BREAK_BEFORE_BRACE,
    MACRO_ESCAPED_DOLLAR_PREFIX,
    HIGHER_RANKED_BINDER_OPEN,
    HIGHER_RANKED_BINDER_CLOSE,
    MACRO_INNER_DOC_CONTEXT,
    LEADING_INNER_DOC_CONTEXT,
    MISPLACED_JUMP_DOC_COMMENT,
    FUNCTION_POINTER_SAFE
};

#include "frontmatter.h"

typedef struct {
    Frontmatter frontmatter;
    uint32_t skip_break_lookahead_until;
    uint32_t binder_depth;
    uint8_t opening_hash_count;
    uint8_t literal_suffix_pending;
} Scanner;

void *tree_sitter_rust_external_scanner_create(void) { return ts_calloc(1, sizeof(Scanner)); }

void tree_sitter_rust_external_scanner_destroy(void *payload) { ts_free((Scanner *)payload); }

unsigned tree_sitter_rust_external_scanner_serialize(void *payload, char *buffer) {
    Scanner *scanner = (Scanner *)payload;
    const bool frontmatter = scanner->frontmatter.fence_length || scanner->frontmatter.allowed ||
        scanner->frontmatter.shebang_allowed;
    if (!scanner->skip_break_lookahead_until && !scanner->binder_depth && !frontmatter &&
        !scanner->opening_hash_count && !scanner->literal_suffix_pending) return 0;
    buffer[0] = (char)scanner->opening_hash_count;
    buffer[1] = (char)scanner->literal_suffix_pending;
    if (!scanner->skip_break_lookahead_until && !scanner->binder_depth && !frontmatter) return 2;
    buffer[2] = (char)scanner->frontmatter.fence_length;
    buffer[3] = scanner->frontmatter.allowed;
    buffer[4] = scanner->frontmatter.shebang_allowed;
    unsigned length = 5;
    if (!scanner->skip_break_lookahead_until && !scanner->binder_depth) return length;
    memcpy(buffer + length, &scanner->skip_break_lookahead_until, sizeof scanner->skip_break_lookahead_until);
    length += sizeof scanner->skip_break_lookahead_until;
    if (!scanner->binder_depth) return length;
    memcpy(buffer + length, &scanner->binder_depth, sizeof scanner->binder_depth);
    return length + sizeof scanner->binder_depth;
}

void tree_sitter_rust_external_scanner_deserialize(void *payload, const char *buffer, unsigned length) {
    Scanner *scanner = (Scanner *)payload;
    *scanner = (Scanner){0};
    if (length == 0) return;
    scanner->opening_hash_count = (uint8_t)buffer[0];
    if (length >= 2) scanner->literal_suffix_pending = (uint8_t)buffer[1];
    if (length >= 5) {
        scanner->frontmatter.fence_length = (uint8_t)buffer[2];
        scanner->frontmatter.allowed = buffer[3] != 0;
        scanner->frontmatter.shebang_allowed = buffer[4] != 0;
    }
    unsigned offset = 5;
    if (length >= offset + sizeof scanner->skip_break_lookahead_until) {
        memcpy(&scanner->skip_break_lookahead_until, buffer + offset, sizeof scanner->skip_break_lookahead_until);
        offset += sizeof scanner->skip_break_lookahead_until;
        if (length >= offset + sizeof scanner->binder_depth) {
            memcpy(&scanner->binder_depth, buffer + offset, sizeof scanner->binder_depth);
        }
    }
}

static inline bool is_num_char(int32_t c) { return c == '_' || is_ascii_digit(c); }

static inline bool is_alpha(int32_t c) {
    if (c < 0x80) return is_ascii_alpha(c);
    return iswalpha((wint_t)c);
}

static inline bool ascii_identifier_start(int32_t c) {
    return c == '_' || is_ascii_alpha(c);
}

static inline void advance(TSLexer *lexer) { lexer->advance(lexer, false); }

static inline void skip(TSLexer *lexer) { lexer->advance(lexer, true); }

static inline bool scan_range_unary_endpoint_start(TSLexer *lexer);

static inline bool process_string(TSLexer *lexer) {
    bool has_content = false;
    for (;;) {
        if (lexer->lookahead == '\"' || lexer->lookahead == '\\') {
            break;
        }
        if (at_eof(lexer)) {
            return false;
        }
        has_content = true;
        advance(lexer);
    }
    lexer->result_symbol = STRING_CONTENT;
    lexer->mark_end(lexer);
    return has_content;
}

static inline bool scan_raw_string_start_rest(Scanner *scanner, TSLexer *lexer);

static inline bool scan_raw_string_start(Scanner *scanner, TSLexer *lexer) {
    if (lexer->lookahead == 'b' || lexer->lookahead == 'c') {
        advance(lexer);
    }
    if (lexer->lookahead != 'r') {
        return false;
    }
    advance(lexer);

    return scan_raw_string_start_rest(scanner, lexer);
}

static inline bool scan_raw_string_start_rest(Scanner *scanner, TSLexer *lexer) {
    uint8_t opening_hash_count = 0;
    while (lexer->lookahead == '#') {
        if (opening_hash_count == 255) return false;
        advance(lexer);
        opening_hash_count++;
    }

    if (lexer->lookahead != '"') {
        return false;
    }
    advance(lexer);
    scanner->opening_hash_count = opening_hash_count;

    lexer->result_symbol = RAW_STRING_LITERAL_START;
    return true;
}

static inline bool scan_raw_string_content(Scanner *scanner, TSLexer *lexer) {
    for (;;) {
        if (at_eof(lexer)) {
            return false;
        }
        if (lexer->lookahead == '"') {
            lexer->mark_end(lexer);
            advance(lexer);
            unsigned hash_count = 0;
            while (lexer->lookahead == '#' && hash_count < scanner->opening_hash_count) {
                advance(lexer);
                hash_count++;
            }
            if (hash_count == scanner->opening_hash_count) {
                lexer->result_symbol = RAW_STRING_LITERAL_CONTENT;
                return true;
            }
        } else {
            advance(lexer);
        }
    }
}

static void mark_string_end(Scanner *scanner, TSLexer *lexer);

static inline bool scan_raw_string_end(Scanner *scanner, TSLexer *lexer) {
    advance(lexer);
    for (unsigned i = 0; i < scanner->opening_hash_count; i++) {
        advance(lexer);
    }
    lexer->result_symbol = RAW_STRING_LITERAL_END;
    mark_string_end(scanner, lexer);
    return true;
}

static inline bool scan_string_tokens(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
    if (scanner->literal_suffix_pending && valid_symbols[LITERAL_SUFFIX_START]) {
        scanner->literal_suffix_pending = 0;
        lexer->result_symbol = LITERAL_SUFFIX_START;
        return true;
    }
    if (valid_symbols[STRING_CONTENT] && !valid_symbols[TRAILING_DOT_FLOAT_LITERAL] && process_string(lexer)) return true;
    if (!valid_symbols[STRING_CLOSE] || lexer->lookahead != '"') return false;
    advance(lexer);
    lexer->result_symbol = STRING_CLOSE;
    mark_string_end(scanner, lexer);
    return true;
}

static bool is_literal_suffix_candidate(int32_t c);

// The zero-width marker gates the internal suffix token: token.immediate alone still permits comment extras.
static void mark_string_end(Scanner *scanner, TSLexer *lexer) {
    lexer->mark_end(lexer);
    scanner->literal_suffix_pending = is_literal_suffix_candidate(lexer->lookahead);
}

static bool is_literal_suffix_candidate(int32_t c) {
    // Unicode validity is checked by the internal lexer after the marker. Exclude whitespace here so it cannot
    // create a suffix path after trivia, including characters that the Wasm C locale does not classify as spaces.
    if (c < 0x80) return ascii_identifier_start(c);
    if (c >= 0x2000 && c <= 0x200a) return false;
    switch (c) {
        case 0x85: case 0xa0: case 0x1680:
        case 0x200e: case 0x200f:
        case 0x2028: case 0x2029: case 0x202f: case 0x205f: case 0x3000: case 0xfeff:
            return false;
        default:
            return true;
    }
}

static inline bool process_trailing_dot_float_literal(TSLexer *lexer) {
    lexer->result_symbol = TRAILING_DOT_FLOAT_LITERAL;
    advance(lexer);
    while (is_num_char(lexer->lookahead)) {
        advance(lexer);
    }
    if (lexer->lookahead != '.') {
        return false;
    }
    advance(lexer);
    if (is_alpha(lexer->lookahead) || is_num_char(lexer->lookahead) || lexer->lookahead == '.') {
        return false;
    }
    lexer->mark_end(lexer);
    return true;
}

static inline bool process_line_doc_comment(TSLexer *lexer, const bool *valid_symbols) {
    if (valid_symbols[LINE_OUTER_DOC_MARKER] || valid_symbols[LINE_INNER_DOC_MARKER]) {
        if (valid_symbols[LINE_OUTER_DOC_MARKER] && lexer->lookahead == '/') {
            lexer->result_symbol = LINE_OUTER_DOC_MARKER;
        } else if (valid_symbols[LINE_INNER_DOC_MARKER] && lexer->lookahead == '!') {
            lexer->result_symbol = LINE_INNER_DOC_MARKER;
        } else {
            return false;
        }
        advance(lexer);
        lexer->mark_end(lexer);
        return true;
    }

    lexer->result_symbol = LINE_DOC_CONTENT;
    for (;;) {
        if (lexer->lookahead == '\n') {
            advance(lexer);
            return true;
        }
        if (at_eof(lexer)) {
            return true;
        }
        advance(lexer);
    }
}

typedef enum {
    LeftForwardSlash,
    LeftAsterisk,
    Continuing,
} BlockCommentState;

typedef struct {
    BlockCommentState state;
    unsigned nestingDepth;
} BlockCommentProcessing;

static inline void process_left_forward_slash(BlockCommentProcessing *processing, int32_t current) {
    if (current == '*') {
        processing->nestingDepth += 1;
    } else if (current == '/') {
        processing->state = LeftForwardSlash;
        return;
    }
    processing->state = Continuing;
}

static inline void process_left_asterisk(BlockCommentProcessing *processing, int32_t current, TSLexer *lexer) {
    if (current == '*') {
        if (processing->nestingDepth == 1) lexer->mark_end(lexer);
        processing->state = LeftAsterisk;
        return;
    }

    if (current == '/') {
        processing->nestingDepth -= 1;
    }

    processing->state = Continuing;
}

static inline void process_continuing(BlockCommentProcessing *processing, int32_t current, TSLexer *lexer) {
    switch (current) {
        case '/':
            processing->state = LeftForwardSlash;
            break;
        case '*':
            if (processing->nestingDepth == 1) lexer->mark_end(lexer);
            processing->state = LeftAsterisk;
            break;
    }
}

static inline bool scan_block_comment_content(TSLexer *lexer, int32_t first);

static inline bool process_block_comment(TSLexer *lexer, const bool *valid_symbols) {
    int32_t first = lexer->lookahead;
    // Paths reaching scan_block_comment_content must advance once so first is the character just consumed.
    if (valid_symbols[BLOCK_INNER_DOC_MARKER] && first == '!') {
        lexer->result_symbol = BLOCK_INNER_DOC_MARKER;
        advance(lexer);
        return true;
    }
    if (valid_symbols[BLOCK_OUTER_DOC_MARKER] && first == '*') {
        advance(lexer);
        lexer->mark_end(lexer);
        if (lexer->lookahead == '/') return false;
        if (lexer->lookahead != '*') {
            lexer->result_symbol = BLOCK_OUTER_DOC_MARKER;
            return true;
        }
    } else {
        advance(lexer);
    }
    return valid_symbols[BLOCK_COMMENT_CONTENT] && scan_block_comment_content(lexer, first);
}

static inline bool scan_block_comment_content(TSLexer *lexer, int32_t first) {
    BlockCommentProcessing processing = {Continuing, 1};
    if (first == '*') {
        if (lexer->lookahead == '/') return false;
        processing.state = LeftAsterisk;
    } else if (first == '/') {
        processing.state = LeftForwardSlash;
    }
    while (processing.nestingDepth != 0 && !at_eof(lexer)) {
        int32_t current = lexer->lookahead;
        if (processing.state == LeftForwardSlash) process_left_forward_slash(&processing, current);
        else if (processing.state == LeftAsterisk) process_left_asterisk(&processing, current, lexer);
        else process_continuing(&processing, current, lexer);
        advance(lexer);
    }
    // Mark end at EOF when unterminated so recovery only inserts the missing closing delimiter.
    if (processing.nestingDepth != 0) lexer->mark_end(lexer);
    lexer->result_symbol = BLOCK_COMMENT_CONTENT;
    return true;
}

static bool scan_macro_metavariable_name(Scanner *scanner, TSLexer *lexer, bool raw_string_valid);
static bool scan_foreign_declaration_start(TSLexer *lexer);
static bool scan_function_pointer_safe(TSLexer *lexer);
static bool skip_pub_visibility(TSLexer *lexer);
static bool foreign_restricted_visibility(TSLexer *lexer);
static bool foreign_in_path(TSLexer *lexer);
static bool foreign_path_sep(TSLexer *lexer);
static bool foreign_identifier(TSLexer *lexer);
static bool foreign_word(TSLexer *lexer, const char *word);
static inline bool foreign_identifier_continue(int32_t c);
static bool skip_trivia(TSLexer *lexer);
static bool scan_trivia(TSLexer *lexer, bool stop_at_outer_doc);
static bool skip_trivia_comment(TSLexer *lexer, bool stop_at_outer_doc);
static bool skip_trivia_line_comment(TSLexer *lexer, bool stop_at_outer_doc);
static bool skip_block_comment_body(TSLexer *lexer);
static inline bool scanner_whitespace(int32_t c);
static bool scan_comment_start(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols, const TSLexerCheckpoint *break_boundary);
static bool can_look_past_break(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols);
static bool mark_break_before_brace(TSLexer *lexer, const TSLexerCheckpoint *boundary);
static bool skip_break_comment(TSLexer *lexer, bool line, bool third_star);
static bool scan_full_doc_comment(TSLexer *lexer, bool line, enum TokenType token);
static enum TokenType doc_comment_diagnostic(const bool *valid_symbols, bool inner, bool doc, bool attached);
static bool doc_has_no_owner(const bool *valid_symbols, bool inner, bool unattached_outer);
static bool look_past_break_comment(Scanner *scanner, TSLexer *lexer, const TSLexerCheckpoint *boundary,
                                    bool line, bool third_star);
static inline bool is_outer_comment_prefix(TSLexer *lexer, bool line);
static enum TokenType outer_comment_token(TSLexer *lexer, const bool *valid_symbols, bool line);
static bool outer_comment_has_following_token(TSLexer *lexer, bool line);
static inline void skip_token_whitespace(TSLexer *lexer, bool rust_only);
static bool scan_trailing_type_bound_plus(TSLexer *lexer);
static bool scan_macro_escaped_dollar_prefix(TSLexer *lexer);
static bool scan_higher_ranked_binder_delimiter(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols);
static bool scan_word_or_literal(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols);

// code-gauge-allow functionCognitiveComplexity -- flat external-token dispatch entrypoint
// code-gauge-allow functionNcss -- flat external-token dispatch entrypoint
bool tree_sitter_rust_external_scanner_scan(void *payload, TSLexer *lexer, const bool *valid_symbols) {
    Scanner *scanner = (Scanner *)payload;
    // Recovery enables every external token; only comment starts are safe without parser context.
    if (valid_symbols[ERROR_SENTINEL]) {
        skip_token_whitespace(lexer, false);
        return lexer->lookahead == '/' && scan_comment_start(scanner, lexer, valid_symbols, NULL);
    }

    if (valid_symbols[FRONTMATTER_CONTEXT] || valid_symbols[FRONTMATTER_CONTENT] ||
        valid_symbols[FRONTMATTER_HEADER_END] || valid_symbols[FRONTMATTER_END] ||
        (valid_symbols[SHEBANG] && lexer->lookahead == '#')) {
        return scan_frontmatter_token(&scanner->frontmatter, lexer, valid_symbols);
    }

    if (valid_symbols[BLOCK_COMMENT_CONTENT] || valid_symbols[BLOCK_INNER_DOC_MARKER] ||
        valid_symbols[BLOCK_OUTER_DOC_MARKER]) {
        return process_block_comment(lexer, valid_symbols);
    }

    if (scan_string_tokens(scanner, lexer, valid_symbols)) return true;

    if (valid_symbols[LINE_DOC_CONTENT] || valid_symbols[LINE_OUTER_DOC_MARKER] ||
        valid_symbols[LINE_INNER_DOC_MARKER]) {
        return process_line_doc_comment(lexer, valid_symbols);
    }

    if (valid_symbols[RAW_STRING_LITERAL_CONTENT]) {
        return scan_raw_string_content(scanner, lexer);
    }

    if (valid_symbols[TRAILING_TYPE_BOUND_PLUS]) skip_token_whitespace(lexer, true);
    if (valid_symbols[TRAILING_TYPE_BOUND_PLUS] && lexer->lookahead == '+') {
        return scan_trailing_type_bound_plus(lexer);
    }

    TSLexerCheckpoint checkpoint;
    const TSLexerCheckpoint *break_boundary = can_look_past_break(scanner, lexer, valid_symbols) ? &checkpoint : NULL;
    if (break_boundary) lexer->get_checkpoint(lexer, &checkpoint);
    skip_token_whitespace(lexer, valid_symbols[FRONTMATTER_START]);
    if (valid_symbols[FRONTMATTER_START] && lexer->lookahead == '-') {
        return scan_frontmatter_start(&scanner->frontmatter, lexer);
    }
    if (valid_symbols[MACRO_ESCAPED_DOLLAR_PREFIX] && lexer->lookahead == '$') {
        return scan_macro_escaped_dollar_prefix(lexer);
    }
    if (scan_higher_ranked_binder_delimiter(scanner, lexer, valid_symbols)) return true;
    if (lexer->lookahead == '/') return scan_comment_start(scanner, lexer, valid_symbols, break_boundary);
    if (mark_break_before_brace(lexer, break_boundary)) return true;
    if (valid_symbols[FOREIGN_DECLARATION_CONTEXT] && valid_symbols[FOREIGN_DECLARATION_START]) {
        return scan_foreign_declaration_start(lexer);
    }

    if (valid_symbols[MACRO_METAVARIABLE_NAME] && ascii_identifier_start(lexer->lookahead)) {
        return scan_macro_metavariable_name(scanner, lexer, valid_symbols[RAW_STRING_LITERAL_START]);
    }

    if (valid_symbols[RANGE_UNARY_ENDPOINT_START] &&
        (lexer->lookahead == '*' || lexer->lookahead == '-' || lexer->lookahead == '!' || lexer->lookahead == '&' ||
         lexer->lookahead == '/')) {
        return scan_range_unary_endpoint_start(lexer);
    }

    return scan_word_or_literal(scanner, lexer, valid_symbols);
}

static bool scan_higher_ranked_binder_delimiter(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
    if (valid_symbols[HIGHER_RANKED_BINDER_OPEN] && lexer->lookahead == '<') {
        lexer->result_symbol = HIGHER_RANKED_BINDER_OPEN;
        scanner->binder_depth++;
    } else if (valid_symbols[HIGHER_RANKED_BINDER_CLOSE] && lexer->lookahead == '>') {
        lexer->result_symbol = HIGHER_RANKED_BINDER_CLOSE;
        if (scanner->binder_depth) scanner->binder_depth--;
    } else {
        return false;
    }
    advance(lexer);
    return true;
}

static bool scan_macro_escaped_dollar_prefix(TSLexer *lexer) {
    advance(lexer);
    lexer->mark_end(lexer);
    if (!scan_trivia(lexer, true) || lexer->lookahead != '$') return false;
    lexer->result_symbol = MACRO_ESCAPED_DOLLAR_PREFIX;
    return true;
}

static bool scan_word_or_literal(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
    if (valid_symbols[FUNCTION_POINTER_SAFE] && lexer->lookahead == 's') return scan_function_pointer_safe(lexer);

    if (valid_symbols[RAW_STRING_LITERAL_START] &&
        (lexer->lookahead == 'r' || lexer->lookahead == 'b' || lexer->lookahead == 'c')) {
        return scan_raw_string_start(scanner, lexer);
    }

    if (valid_symbols[RAW_STRING_LITERAL_END] && lexer->lookahead == '"') {
        return scan_raw_string_end(scanner, lexer);
    }

    return valid_symbols[TRAILING_DOT_FLOAT_LITERAL] && is_ascii_digit(lexer->lookahead) &&
        process_trailing_dot_float_literal(lexer);
}

static bool scan_trailing_type_bound_plus(TSLexer *lexer) {
    advance(lexer);
    lexer->mark_end(lexer);
    for (;;) {
        while (rust_whitespace(lexer->lookahead)) advance(lexer);
        if (lexer->lookahead != '/') break;
        advance(lexer);
        if (!skip_trivia_comment(lexer, false)) return false;
    }
    lexer->result_symbol = TRAILING_TYPE_BOUND_PLUS;
    switch (lexer->lookahead) {
        case ';': case ',': case '>': case ')': case ']': case '}': case '{': case '=':
            return true;
        case ':':
            advance(lexer);
            return lexer->lookahead != ':';
        case 'w':
            return foreign_word(lexer, "where");
        default:
            return at_eof(lexer);
    }
}

// code-gauge-allow functionCognitiveComplexity -- single-pass metavariable vs literal-prefix check
static bool scan_macro_metavariable_name(Scanner *scanner, TSLexer *lexer, bool raw_string_valid) {
    int32_t c = lexer->lookahead;
    char prefix[2] = {0};
    unsigned length = 0;
    do {
        if (length < sizeof(prefix)) prefix[length] = (char)c;
        length++;
        advance(lexer);
        c = lexer->lookahead;
    } while (ascii_identifier_start(c) || is_ascii_digit(c));
    if (c >= 0x80 && !rust_whitespace(c)) return false;
    bool byte_prefix = length == 1 && prefix[0] == 'b';
    bool string_prefix = length == 1 && (prefix[0] == 'r' || prefix[0] == 'c' || byte_prefix);
    bool raw_prefix = (length == 1 && prefix[0] == 'r') ||
        (length == 2 && (prefix[0] == 'b' || prefix[0] == 'c') && prefix[1] == 'r');
    if (raw_prefix && (c == '"' || c == '#')) {
        return raw_string_valid && scan_raw_string_start_rest(scanner, lexer);
    }
    if ((c == '"' && string_prefix) || (c == '\'' && byte_prefix)) return false;
    lexer->mark_end(lexer);
    lexer->result_symbol = MACRO_METAVARIABLE_NAME;
    return true;
}

static inline bool scan_range_unary_endpoint_start(TSLexer *lexer) {
    lexer->mark_end(lexer);
    if (!skip_trivia(lexer)) return false;
    if (lexer->lookahead != '*' && lexer->lookahead != '-' && lexer->lookahead != '!' && lexer->lookahead != '&') {
        return false;
    }
    advance(lexer);
    lexer->result_symbol = RANGE_UNARY_ENDPOINT_START;
    return true;
}

static bool scan_foreign_declaration_start(TSLexer *lexer) {
    lexer->mark_end(lexer);
    if (lexer->lookahead == 'p' && !skip_pub_visibility(lexer)) return false;
    if (lexer->lookahead == 'c' && (!foreign_word(lexer, "crate") || !skip_trivia(lexer))) return false;
    bool safe = lexer->lookahead == 's';
    if (!foreign_word(lexer, safe ? "safe" : "unsafe") || !skip_trivia(lexer)) return false;
    bool function = lexer->lookahead == 'f';
    if (function && !safe) return false;
    if (!foreign_word(lexer, function ? "fn" : "static")) return false;
    lexer->result_symbol = FOREIGN_DECLARATION_START;
    return true;
}

static bool scan_function_pointer_safe(TSLexer *lexer) {
    if (!foreign_word(lexer, "safe")) return false;
    lexer->mark_end(lexer);
    if (!scan_trivia(lexer, true)) return false;
    if (!foreign_word(lexer, lexer->lookahead == 'f' ? "fn" : "extern")) return false;
    lexer->result_symbol = FUNCTION_POINTER_SAFE;
    return true;
}

static bool skip_pub_visibility(TSLexer *lexer) {
    if (!foreign_word(lexer, "pub") || !skip_trivia(lexer)) return false;
    if (lexer->lookahead != '(') return true;
    advance(lexer);
    if (!foreign_restricted_visibility(lexer) || lexer->lookahead != ')') return false;
    advance(lexer);
    return skip_trivia(lexer);
}

static bool foreign_restricted_visibility(TSLexer *lexer) {
    if (!skip_trivia(lexer)) return false;
    if (lexer->lookahead == 'i') return foreign_in_path(lexer);
    if (lexer->lookahead == 'c') return foreign_word(lexer, "crate") && skip_trivia(lexer);
    if (lexer->lookahead != 's') return false;
    advance(lexer);
    return foreign_word(lexer, lexer->lookahead == 'e' ? "elf" : "uper") && skip_trivia(lexer);
}

static bool foreign_in_path(TSLexer *lexer) {
    if (!foreign_word(lexer, "in") || !skip_trivia(lexer)) return false;
    if (lexer->lookahead == ':' && !foreign_path_sep(lexer)) return false;
    for (;;) {
        if (!foreign_identifier(lexer) || !skip_trivia(lexer)) return false;
        if (lexer->lookahead != ':') return true;
        if (!foreign_path_sep(lexer)) return false;
    }
}

static bool foreign_path_sep(TSLexer *lexer) {
    advance(lexer);
    if (lexer->lookahead != ':') return false;
    advance(lexer);
    return skip_trivia(lexer);
}

static bool foreign_identifier(TSLexer *lexer) {
    if (lexer->lookahead == '$') advance(lexer);
    bool started = false;
    if (lexer->lookahead == 'r') {
        advance(lexer);
        started = true;
        if (lexer->lookahead == '#') { advance(lexer); started = false; }
    }
    if (!started) {
        int32_t c = lexer->lookahead;
        if (!ascii_identifier_start(c) && !(c >= 0x80 && !rust_whitespace(c))) return false;
        advance(lexer);
    }
    while (foreign_identifier_continue(lexer->lookahead)) advance(lexer);
    return true;
}

static bool foreign_word(TSLexer *lexer, const char *word) {
    for (; *word; word++) {
        if (lexer->lookahead != *word) return false;
        advance(lexer);
    }
    return !foreign_identifier_continue(lexer->lookahead);
}

static inline bool foreign_identifier_continue(int32_t c) {
    return ascii_identifier_start(c) || is_ascii_digit(c) || (c >= 0x80 && !rust_whitespace(c));
}

static bool skip_trivia(TSLexer *lexer) { return scan_trivia(lexer, false); }

static bool scan_trivia(TSLexer *lexer, bool stop_at_outer_doc) {
    for (;;) {
        while (scanner_whitespace(lexer->lookahead)) advance(lexer);
        if (lexer->lookahead != '/') return true;
        advance(lexer);
        if (!skip_trivia_comment(lexer, stop_at_outer_doc)) return false;
    }
}

static bool skip_trivia_comment(TSLexer *lexer, bool stop_at_outer_doc) {
    if (lexer->lookahead == '/') return skip_trivia_line_comment(lexer, stop_at_outer_doc);
    if (lexer->lookahead != '*') return false;
    advance(lexer);
    if (stop_at_outer_doc && lexer->lookahead == '*') {
        advance(lexer);
        if (lexer->lookahead == '/') { advance(lexer); return true; }
        if (lexer->lookahead != '*') return false;
    }
    return skip_block_comment_body(lexer);
}

static bool skip_trivia_line_comment(TSLexer *lexer, bool stop_at_outer_doc) {
    advance(lexer);
    if (stop_at_outer_doc && lexer->lookahead == '/') {
        advance(lexer);
        if (lexer->lookahead != '/') return false;
    }
    while (lexer->lookahead != '\n' && !at_eof(lexer)) advance(lexer);
    return true;
}

static bool skip_block_comment_body(TSLexer *lexer) {
    unsigned depth = 1;
    while (depth > 0 && !at_eof(lexer)) {
        int32_t previous = lexer->lookahead;
        advance(lexer);
        if (previous == '/' && lexer->lookahead == '*') { advance(lexer); depth++; }
        else if (previous == '*' && lexer->lookahead == '/') { advance(lexer); depth--; }
    }
    return depth == 0;
}

static inline bool scanner_whitespace(int32_t c) {
    if (c < 0x80) return c == ' ' || ((uint32_t)c - '\t') < 5u;
    return rust_whitespace(c) || iswspace((wint_t)c);
}

static bool can_look_past_break(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols) {
    if (!valid_symbols[BREAK_BEFORE_BRACE]) return false;
    if (!scanner->skip_break_lookahead_until) return true;
    TSLexerPosition current;
    lexer->get_position(lexer, &current);
    if (current.bytes < scanner->skip_break_lookahead_until) return false;
    scanner->skip_break_lookahead_until = 0;
    return true;
}

static bool mark_break_before_brace(TSLexer *lexer, const TSLexerCheckpoint *boundary) {
    if (!boundary || lexer->lookahead != '{') return false;
    lexer->mark_start(lexer, boundary);
    lexer->mark_end_at(lexer, boundary);
    lexer->result_symbol = BREAK_BEFORE_BRACE;
    return true;
}

// code-gauge-allow functionCognitiveComplexity -- Keeps the comment token when break lookahead fails.
// code-gauge-allow functionNcss -- Token start classification and break lookahead share the consumed comment prefix.
static bool scan_comment_start(Scanner *scanner, TSLexer *lexer, const bool *valid_symbols, const TSLexerCheckpoint *break_boundary) {
    advance(lexer);
    bool line = lexer->lookahead == '/';
    if (!line && lexer->lookahead != '*') return false;
    advance(lexer);
    lexer->mark_end(lexer);
    bool inner = lexer->lookahead == '!';
    bool third_star = !line && lexer->lookahead == '*';
    bool doc = is_outer_comment_prefix(lexer, line);
    bool attached = valid_symbols[line ? OUTER_LINE_COMMENT_START : OUTER_BLOCK_COMMENT_START];
    enum TokenType diagnostic = doc_comment_diagnostic(valid_symbols, inner, doc, attached);
    if (diagnostic != ERROR_SENTINEL) return scan_full_doc_comment(lexer, line, diagnostic);
    if (doc_has_no_owner(valid_symbols, inner, scanner->binder_depth && doc && !attached)) return false;
    if (line && inner) {
        if (!valid_symbols[EXTRA_LINE_DOC_COMMENT_START]) return false;
        lexer->result_symbol = EXTRA_LINE_DOC_COMMENT_START;
        return true;
    }
    enum TokenType token = line ? ORDINARY_LINE_COMMENT : ORDINARY_BLOCK_COMMENT_START;
    if (doc) token = outer_comment_token(lexer, valid_symbols, line);
    if (!valid_symbols[token]) return false;
    if (token == ORDINARY_LINE_COMMENT) {
        while (lexer->lookahead != '\n' && !at_eof(lexer)) advance(lexer);
        lexer->mark_end(lexer);
    }
    if (break_boundary && !doc && look_past_break_comment(scanner, lexer, break_boundary, line, third_star)) return true;
    lexer->result_symbol = token;
    return true;
}

static enum TokenType doc_comment_diagnostic(const bool *valid_symbols, bool inner, bool doc, bool attached) {
    if (valid_symbols[ERROR_SENTINEL] || (!inner && !doc)) return ERROR_SENTINEL;
    if (valid_symbols[MACRO_DOC_SEPARATOR]) return MACRO_DOC_SEPARATOR;
    if (valid_symbols[MISPLACED_JUMP_DOC_COMMENT]) return MISPLACED_JUMP_DOC_COMMENT;
    if ((inner || !attached) && valid_symbols[MISPLACED_LIFETIME_DOC_COMMENT]) return MISPLACED_LIFETIME_DOC_COMMENT;
    return ERROR_SENTINEL;
}

static bool doc_has_no_owner(const bool *valid_symbols, bool inner, bool unattached_outer) {
    if (valid_symbols[ERROR_SENTINEL] || valid_symbols[MACRO_INNER_DOC_CONTEXT]) return false;
    return inner ? !valid_symbols[LEADING_INNER_DOC_CONTEXT] : unattached_outer;
}

static bool scan_full_doc_comment(TSLexer *lexer, bool line, enum TokenType token) {
    if (line) {
        while (lexer->lookahead != '\n' && lexer->lookahead != '\r' && !at_eof(lexer)) advance(lexer);
    } else if (!skip_block_comment_body(lexer)) {
        return false;
    }
    lexer->mark_end(lexer);
    lexer->result_symbol = token;
    return true;
}

static bool look_past_break_comment(Scanner *scanner, TSLexer *lexer, const TSLexerCheckpoint *boundary,
                                    bool line, bool third_star) {
    if (!skip_break_comment(lexer, line, third_star)) return false;
    if (scan_trivia(lexer, true) && mark_break_before_brace(lexer, boundary)) return true;
    TSLexerPosition scanned;
    lexer->get_position(lexer, &scanned);
    scanner->skip_break_lookahead_until = scanned.bytes;
    return false;
}

static bool skip_break_comment(TSLexer *lexer, bool line, bool third_star) {
    if (line) return true;
    if (third_star && lexer->lookahead == '/') {
        advance(lexer);
        return true;
    }
    return skip_block_comment_body(lexer);
}

static inline bool is_outer_comment_prefix(TSLexer *lexer, bool line) {
    if (lexer->lookahead != (line ? '/' : '*')) return false;
    advance(lexer);
    return line ? lexer->lookahead != '/' : lexer->lookahead != '*' && lexer->lookahead != '/';
}

static enum TokenType outer_comment_token(TSLexer *lexer, const bool *valid_symbols, bool line) {
    enum TokenType fallback = line ? EXTRA_LINE_DOC_COMMENT_START : ORDINARY_BLOCK_COMMENT_START;
    if (valid_symbols[ERROR_SENTINEL]) return fallback;
    enum TokenType attached = line ? OUTER_LINE_COMMENT_START : OUTER_BLOCK_COMMENT_START;
    if (valid_symbols[attached]) return attached;
    enum TokenType orphan = line ? ORPHAN_LINE_DOC_COMMENT_START : ORPHAN_BLOCK_DOC_COMMENT_START;
    if (valid_symbols[orphan] && !outer_comment_has_following_token(lexer, line)) return orphan;
    return fallback;
}

static bool outer_comment_has_following_token(TSLexer *lexer, bool line) {
    if (line) {
        while (lexer->lookahead != '\n' && !at_eof(lexer)) advance(lexer);
    } else if (!skip_block_comment_body(lexer)) return true;
    if (!scan_trivia(lexer, true)) return true;
    return !at_eof(lexer) && lexer->lookahead != '}' && lexer->lookahead != ')' && lexer->lookahead != ']';
}

static inline void skip_token_whitespace(TSLexer *lexer, bool rust_only) {
    if (rust_only) {
        while (rust_whitespace(lexer->lookahead)) skip(lexer);
    } else {
        while (scanner_whitespace(lexer->lookahead)) skip(lexer);
    }
}

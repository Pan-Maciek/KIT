#include "tree_sitter/parser.h"
#include <stdbool.h>

enum TokenType {
    BLOCK_COMMENT,
    WHEN_END,
};

void *tree_sitter_kit_external_scanner_create() {
    return NULL;
}

void tree_sitter_kit_external_scanner_destroy(void *payload) {
}

unsigned tree_sitter_kit_external_scanner_serialize(void *payload, char *buffer) {
    return 0;
}

void tree_sitter_kit_external_scanner_deserialize(void *payload, const char *buffer, unsigned length) {
}

static void advance(TSLexer *lexer) {
    lexer->advance(lexer, false);
}

static void skip(TSLexer *lexer) {
    lexer->advance(lexer, true);
}

static bool is_ident_char(int32_t c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static bool scan_block_comment(TSLexer *lexer) {
    if (lexer->lookahead != '/') {
        return false;
    }
    advance(lexer);
    if (lexer->lookahead != '*') {
        return false;
    }
    advance(lexer);

    unsigned depth = 1;
    while (depth > 0 && !lexer->eof(lexer)) {
        if (lexer->lookahead == '/') {
            advance(lexer);
            if (lexer->lookahead == '*') {
                advance(lexer);
                depth++;
            }
        } else if (lexer->lookahead == '*') {
            advance(lexer);
            if (lexer->lookahead == '/') {
                advance(lexer);
                depth--;
            }
        } else {
            advance(lexer);
        }
    }

    lexer->result_symbol = BLOCK_COMMENT;
    return true;
}

bool tree_sitter_kit_external_scanner_scan(void *payload, TSLexer *lexer, const bool *valid_symbols) {
    if (valid_symbols[WHEN_END]) {
        bool saw_newline = false;
        while (lexer->lookahead == ' ' || lexer->lookahead == '\t' ||
               lexer->lookahead == '\n' || lexer->lookahead == '\r') {
            if (lexer->lookahead == '\n') {
                saw_newline = true;
            }
            skip(lexer);
        }
        lexer->mark_end(lexer);
        if (lexer->lookahead == '}' || lexer->eof(lexer)) {
            lexer->result_symbol = WHEN_END;
            return true;
        }
        if (saw_newline) {
            if (lexer->lookahead == '.' || lexer->lookahead == '?' ||
                lexer->lookahead == '&' || lexer->lookahead == '|') {
                return false;
            }
            // Don't end a when-entry before `else` of an `if-else`, unless it's `else ->`.
            if (lexer->lookahead == 'e') {
                skip(lexer);
                if (lexer->lookahead == 'l') {
                    skip(lexer);
                    if (lexer->lookahead == 's') {
                        skip(lexer);
                        if (lexer->lookahead == 'e') {
                            skip(lexer);
                            if (!is_ident_char(lexer->lookahead)) {
                                while (lexer->lookahead == ' ' || lexer->lookahead == '\t') {
                                    skip(lexer);
                                }
                                if (lexer->lookahead != '-') {
                                    return false;
                                }
                            }
                        }
                    }
                }
            }
            lexer->result_symbol = WHEN_END;
            return true;
        }
    }

    if (valid_symbols[BLOCK_COMMENT]) {
        while (lexer->lookahead == ' ' || lexer->lookahead == '\t' ||
               lexer->lookahead == '\n' || lexer->lookahead == '\r') {
            skip(lexer);
        }
        return scan_block_comment(lexer);
    }

    return false;
}

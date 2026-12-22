// Spectra3D Script - lexer (.sps)
#ifndef SPS_LEXER_H
#define SPS_LEXER_H

#include "internal/mem.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    TK_EOF,
    TK_IDENT,
    TK_INT,
    TK_FLOAT,
    TK_STRING,

    // keywords
    TK_LET,
    TK_VAR,
    TK_DEF,
    TK_STATIC,
    TK_CLASS,
    TK_STRUCT,
    TK_EXTENDS,
    TK_LAZY,
    TK_SWITCH,
    TK_CASE,
    TK_DEFAULT,
    TK_TRY,
    TK_CATCH,
    TK_FINALLY,
    TK_THROW,
    TK_ENUM,
    TK_IMPORT,
    TK_AS,
    TK_IF,
    TK_ELIF,
    TK_ELSE,
    TK_WHILE,
    TK_FOR,
    TK_IN,
    TK_BREAK,
    TK_CONTINUE,
    TK_RETURN,
    TK_YIELD,
    TK_TRUE,
    TK_FALSE,
    TK_NIL,
    TK_AND,
    TK_OR,
    TK_NOT,

    // pyparse modes
    TK_FILE,
    TK_LIB,

    // punctuation
    TK_LPAREN,
    TK_RPAREN,
    TK_LBRACE,
    TK_RBRACE,
    TK_LBRACKET,
    TK_RBRACKET,
    TK_COMMA,
    TK_DOT,
    TK_SEMI,
    TK_COLON,
    TK_QUESTION,

    // operators
    TK_PLUS,
    TK_MINUS,
    TK_STAR,
    TK_SLASH,
    TK_PERCENT,
    TK_EQ,
    TK_EQ_EQ,
    TK_NE,
    TK_LT,
    TK_LE,
    TK_GT,
    TK_GE,
    TK_PLUS_EQ,
    TK_MINUS_EQ,
    TK_STAR_EQ,
    TK_SLASH_EQ,
    TK_PERCENT_EQ,
    TK_AMP_EQ,
    TK_PIPE_EQ,
    TK_CARET_EQ,
    TK_SHL_EQ,
    TK_SHR_EQ,
    TK_POW_EQ,
    TK_INC,
    TK_DEC,
    TK_ARROW,
    TK_DASH_DOLLAR,
    TK_AMP,
    TK_PIPE,
    TK_CARET,
    TK_TILDE,
    TK_SHL,
    TK_SHR,
    TK_AND_AND,
    TK_OR_OR,
    TK_COALESCE,
    TK_OPT_DOT,
    TK_ELLIPSIS,
    TK_BANG,
    TK_POW
} TokenType;

typedef struct {
    TokenType   type;
    const char* start;
    int         length;
    int         line;
    int         column;
    int64_t     int_val;
    double      float_val;
    bool        is_fstring; // an f-string with {expressions}
} Token;

typedef struct {
    const char* source;
    const char* current;
    int         line;
    size_t      line_start;
    MemSystem*      mem;
    bool        had_error;  // set by lexer_error; lexer_next returns TK_EOF after
} Lexer;

void  lexer_init(Lexer* lexer, const char* source, MemSystem* mem);
Token lexer_next(Lexer* lexer);
const char* token_type_name(TokenType type);

// Processes the escape sequences of a string literal.
char* lexer_unescape(MemSystem* mem, const char* text, int length);

#endif /* SPS_LEXER_H */

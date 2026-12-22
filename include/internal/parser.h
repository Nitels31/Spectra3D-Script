// Spectra3D Script - parser (recursive descent)
#ifndef SPS_PARSER_H
#define SPS_PARSER_H

#include "internal/ast.h"
#include "internal/mem.h"

#include <setjmp.h>

// The host can collect the errors of the parser.
typedef void (*SpsParseErrorHandler)(void* user, int line, const char* message);

typedef struct {
    Lexer   lexer;
    MemSystem*  mem;
    Token   current;
    Token   previous;
    bool    had_error;
    jmp_buf error_jump;
    SpsParseErrorHandler on_error;
    void*   error_user;
    char    file[512];   // the name of the file for the diagnostics
    char**  enum_names;  // registered enum names (for payload constructors)
    int*    enum_lens;
    int     enum_count;
    int     enum_cap;
    int     no_tuple;    // >0 inside call arguments/literals: no "a, b =" tuples
} Parser;

// Returns NULL if a syntax error was found.
Node* parser_parse(Parser* parser, MemSystem* mem, const char* source);

#endif /* SPS_PARSER_H */

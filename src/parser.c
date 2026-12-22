#include "internal/parser.h"
#include "internal/value.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ------------------------------------------------------------------
// helpers
// ------------------------------------------------------------------

static void parse_error_at(Parser* parser, int line, const char* fmt, ...) {
    char message[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(message, sizeof(message), fmt, args);
    va_end(args);

    if (parser->on_error) {
        parser->on_error(parser->error_user, line, message);
    } else {
        fprintf(stderr, "%s:%d:%d: error: %s\n", parser->file, line,
                parser->current.column, message);
    }
    parser->had_error = true;
    longjmp(parser->error_jump, 1);
}

static void advance(Parser* parser) {
    parser->previous = parser->current;
    parser->current = lexer_next(&parser->lexer);
}

static bool check(Parser* parser, TokenType type) {
    return parser->current.type == type;
}

static bool match(Parser* parser, TokenType type) {
    if (!check(parser, type)) return false;
    advance(parser);
    return true;
}

static void consume(Parser* parser, TokenType type, const char* message) {
    if (check(parser, type)) {
        advance(parser);
        return;
    }
    parse_error_at(parser, parser->current.line, "%s (got '%s')", message,
                   token_type_name(parser->current.type));
}

static Node* new_node(Parser* parser, NodeType type) {
    Node* node = (Node*)mem_calloc(parser->mem, 1, sizeof(Node));
    node->type = type;
    node->line = parser->previous.line;
    return node;
}

static void add_child(Parser* parser, Node* parent, Node* child) {
    Node** grown = (Node**)mem_alloc(parser->mem, sizeof(Node*) * (size_t)(parent->child_count + 1));
    if (parent->child_count > 0) {
        memcpy(grown, parent->children, sizeof(Node*) * (size_t)parent->child_count);
    }
    grown[parent->child_count] = child;
    parent->children = grown;
    parent->child_count++;
}

static char* copy_name(Parser* parser, Token token) {
    return mem_strndup(parser->mem, token.start, (size_t)token.length);
}

static void parser_register_enum(Parser* parser, const char* name, int length) {
    if (parser->enum_count == parser->enum_cap) {
        int capacity = parser->enum_cap ? parser->enum_cap * 2 : 8;
        char** names = (char**)mem_alloc(parser->mem, sizeof(char*) * (size_t)capacity);
        int* lens = (int*)mem_alloc(parser->mem, sizeof(int) * (size_t)capacity);
        for (int i = 0; i < parser->enum_count; i++) {
            names[i] = parser->enum_names[i];
            lens[i] = parser->enum_lens[i];
        }
        parser->enum_names = names;
        parser->enum_lens = lens;
        parser->enum_cap = capacity;
    }
    parser->enum_names[parser->enum_count] = mem_strndup(parser->mem, name, (size_t)length);
    parser->enum_lens[parser->enum_count] = length;
    parser->enum_count++;
}

static bool parser_is_enum(Parser* parser, const char* name, int length) {
    for (int i = 0; i < parser->enum_count; i++) {
        if (parser->enum_lens[i] == length && memcmp(parser->enum_names[i], name, (size_t)length) == 0) {
            return true;
        }
    }
    return false;
}

// True when the token stream from the current position (a ',') continues as
// ", target (, target)* =" at nesting depth 0: a tuple assignment. Uses a
// cloned lexer, so the real parser state is untouched.
static bool scan_tuple_assign_ahead(Parser* parser) {
    Lexer lx = parser->lexer;
    Token t = parser->current;
    int depth = 0;
    for (int i = 0; i < 10000; i++) {
        Token prev = t;
        t = lexer_next(&lx);
        // a newline at depth 0 ends the statement unless the previous token
        // clearly continues it (a comma or an operator)
        if (depth == 0 && t.line > prev.line &&
            prev.type != TK_COMMA && prev.type != TK_EQ && prev.type != TK_PLUS &&
            prev.type != TK_MINUS && prev.type != TK_STAR && prev.type != TK_SLASH &&
            prev.type != TK_LPAREN && prev.type != TK_LBRACKET && prev.type != TK_LBRACE) {
            return false;
        }
        switch (t.type) {
            case TK_LPAREN: case TK_LBRACKET: case TK_LBRACE: depth++; break;
            case TK_RPAREN: case TK_RBRACKET:
                if (--depth < 0) return false;
                break;
            case TK_RBRACE:
                if (depth == 0) return false;
                depth--;
                break;
            case TK_EQ:
                if (depth == 0) return true;
                break;
            case TK_SEMI: case TK_EOF:
                return false;
            default: break;
        }
    }
    return false;
}

// True for "ident, ident, ... =" right at the current token (the start of a
// "var a, b = ..." pattern declaration).
static bool scan_pattern_decl_ahead(Parser* parser) {
    Lexer lx = parser->lexer;
    Token t = parser->current;
    if (t.type != TK_IDENT) return false;
    t = lexer_next(&lx);
    if (t.type != TK_COMMA) return false;
    for (;;) {
        t = lexer_next(&lx);
        if (t.type != TK_IDENT) return false;
        t = lexer_next(&lx);
        if (t.type == TK_COMMA) continue;
        return t.type == TK_EQ;
    }
}

// True when the current tokens form a lambda header: "x -> ...", "(x, y) -> ...".
static bool scan_lambda_ahead(Parser* parser) {
    Lexer lx = parser->lexer;
    Token t = parser->current;
    if (t.type == TK_IDENT) {
        return lexer_next(&lx).type == TK_ARROW;
    }
    if (t.type != TK_LPAREN) return false;
    int depth = 0;
    for (int i = 0; i < 10000; i++) {
        t = lexer_next(&lx);
        if (t.type == TK_LPAREN) { depth++; continue; }
        if (t.type == TK_RPAREN) {
            if (--depth < 0) return lexer_next(&lx).type == TK_ARROW;
            continue;
        }
        if (depth != 0) return false;
        if (t.type != TK_IDENT && t.type != TK_COMMA) return false;
    }
    return false;
}

// The colon in front of a block is optional: "if x: { }" and "if x { }".
static void expect_colon(Parser* parser) {
    if (check(parser, TK_COLON)) {
        advance(parser);
    }
}

// The semicolon is optional: a statement ends with a line break as well.
static void expect_semicolon(Parser* parser) {
    if (match(parser, TK_SEMI)) return;
    if (check(parser, TK_RBRACE) || check(parser, TK_EOF)) return; // ';' before '}' is optional
    if (parser->current.line > parser->previous.line) return;      // the line ends the statement
    parse_error_at(parser, parser->current.line, "expected ';' after statement (got '%s')",
                   token_type_name(parser->current.type));
}

// ------------------------------------------------------------------
// top level statements
// ------------------------------------------------------------------

static Node* parse_statement(Parser* parser);
static Node* parse_expression(Parser* parser);
static Node* parse_block(Parser* parser);

static Node* parse_or(Parser* parser);
static Node* parse_and(Parser* parser);
static Node* parse_not(Parser* parser);
static Node* parse_comparison(Parser* parser);
static Node* parse_bitor(Parser* parser);
static Node* parse_bitxor(Parser* parser);
static Node* parse_bitand(Parser* parser);
static Node* parse_shift(Parser* parser);
static Node* parse_pow(Parser* parser);
static Node* parse_term(Parser* parser);
static Node* parse_factor(Parser* parser);
static Node* parse_unary(Parser* parser);
static Node* parse_postfix(Parser* parser);
static Node* parse_primary(Parser* parser);

// Parses an assignment pattern: "[a, obj.x, [b, c]]" or "{name, hp: health}".
// A plain target ("x", "obj.x", "arr[0]") is returned unchanged.
static Node* parse_pattern_target(Parser* parser) {
    if (check(parser, TK_LBRACKET)) {
        advance(parser);
        Node* node = new_node(parser, ND_LIST);
        while (!check(parser, TK_RBRACKET)) {
            if (check(parser, TK_EOF)) {
                parse_error_at(parser, parser->current.line, "unexpected end of file in a pattern");
            }
            add_child(parser, node, parse_pattern_target(parser));
            if (!match(parser, TK_COMMA)) break;
        }
        consume(parser, TK_RBRACKET, "expected ']' after the pattern");
        return node;
    }
    if (check(parser, TK_LBRACE)) {
        advance(parser);
        Node* node = new_node(parser, ND_DICT);
        while (!check(parser, TK_RBRACE)) {
            if (check(parser, TK_EOF)) {
                parse_error_at(parser, parser->current.line, "unexpected end of file in a pattern");
            }
            Node* target = parse_pattern_target(parser);
            Node* key;
            if (check(parser, TK_COLON)) {
                advance(parser);
                if (target->type == ND_STRING) {
                    key = target;
                } else if (target->type == ND_IDENT) {
                    key = new_node(parser, ND_STRING);
                    key->str_val = target->name;
                    key->str_len = target->name_len;
                } else {
                    parse_error_at(parser, target->line, "expected a key in the pattern");
                }
                target = parse_pattern_target(parser);
            } else {
                if (target->type != ND_IDENT) {
                    parse_error_at(parser, target->line, "expected a name or 'key: name' in the pattern");
                }
                key = new_node(parser, ND_STRING);
                key->str_val = target->name;
                key->str_len = target->name_len;
            }
            add_child(parser, node, key);
            add_child(parser, node, target);
            if (!match(parser, TK_COMMA)) break;
        }
        consume(parser, TK_RBRACE, "expected '}' after the pattern");
        return node;
    }
    return parse_postfix(parser);
}

// The loop variable(s) of "for": one ident, or a comma pattern "i, item".
static Node* parse_for_target(Parser* parser) {
    if (check(parser, TK_LBRACKET) || check(parser, TK_LBRACE)) {
        return parse_pattern_target(parser);
    }
    if (!check(parser, TK_IDENT)) {
        parse_error_at(parser, parser->current.line, "expected loop variable name");
    }
    Node* first = parse_pattern_target(parser);
    if (!check(parser, TK_COMMA)) return first;
    Node* node = new_node(parser, ND_LIST);
    add_child(parser, node, first);
    while (match(parser, TK_COMMA)) {
        add_child(parser, node, parse_pattern_target(parser));
    }
    return node;
}

// One "for pattern in iterable if condition" clause of a comprehension.
static Node* parse_comp_clause(Parser* parser) {
    consume(parser, TK_FOR, "expected 'for' in the comprehension");
    Node* clause = new_node(parser, ND_COMP_CLAUSE);
    clause->left = parse_for_target(parser);
    consume(parser, TK_IN, "expected 'in' after the comprehension variable");
    parser->no_tuple++;
    clause->right = parse_expression(parser);
    if (match(parser, TK_IF)) {
        clause->then_branch = parse_expression(parser);
    }
    parser->no_tuple--;
    return clause;
}

static Node* parse_var_decl(Parser* parser, bool is_mutable) {
    Node* decl = new_node(parser, ND_VAR_DECL);
    decl->is_mutable = is_mutable;

    // pattern declaration: "var a, b = pair", "var [a, b] = pair", "var {name, hp} = player"
    if (check(parser, TK_LBRACKET) || check(parser, TK_LBRACE) || scan_pattern_decl_ahead(parser)) {
        Node* pattern;
        if (check(parser, TK_LBRACKET) || check(parser, TK_LBRACE)) {
            pattern = parse_pattern_target(parser);
        } else {
            pattern = new_node(parser, ND_LIST);
            for (;;) {
                add_child(parser, pattern, parse_pattern_target(parser));
                if (!match(parser, TK_COMMA)) break;
            }
        }
        consume(parser, TK_EQ, "expected '=' after the pattern");
        Node* node = new_node(parser, ND_UNPACK_DECL);
        node->is_mutable = is_mutable;
        node->left = pattern;
        node->right = parse_expression(parser);
        if (check(parser, TK_COMMA)) {
            Node* list = new_node(parser, ND_LIST);
            add_child(parser, list, node->right);
            while (match(parser, TK_COMMA)) {
                add_child(parser, list, parse_expression(parser));
            }
            node->right = list;
        }
        expect_semicolon(parser);
        return node;
    }

    int first = 1;
    for (;;) {
        if (!check(parser, TK_IDENT)) {
            parse_error_at(parser, parser->current.line, "expected variable name");
        }
        advance(parser);
        Node* var = new_node(parser, ND_VAR_DECL);
        var->name = copy_name(parser, parser->previous);
        var->name_len = parser->previous.length;
        var->is_mutable = is_mutable;

        if (match(parser, TK_EQ)) {
            // commas separate the declarations here, not tuple elements
            parser->no_tuple++;
            var->right = parse_expression(parser);
            parser->no_tuple--;
        }

        if (first) {
            decl->name = var->name;
            decl->name_len = var->name_len;
            decl->right = var->right;
            first = 0;
        } else {
            add_child(parser, decl, var);
        }

        if (!match(parser, TK_COMMA)) break;
    }
    expect_semicolon(parser);
    return decl;
}

static Node* parse_def(Parser* parser) {
    Node* def = new_node(parser, ND_DEF);

    // the name is optional: "def(x) { }" is an anonymous function
    if (check(parser, TK_IDENT)) {
        advance(parser);
        def->name = copy_name(parser, parser->previous);
        def->name_len = parser->previous.length;
    }

    // operator overloads inside a class: "def operator+(other) { ... }"
    if (def->name && def->name_len == 8 && memcmp(def->name, "operator", 8) == 0) {
        switch (parser->current.type) {
            case TK_PLUS: case TK_MINUS: case TK_STAR: case TK_SLASH:
            case TK_PERCENT: case TK_POW: case TK_EQ_EQ: case TK_NE:
            case TK_LT: case TK_LE: case TK_GT: case TK_GE:
            case TK_AMP: case TK_PIPE: case TK_CARET: case TK_SHL: case TK_SHR: {
                char* op_text = copy_name(parser, parser->current);
                advance(parser);
                size_t total = strlen("@op+") + strlen(op_text) + 1;
                char* synthetic = (char*)mem_alloc(parser->mem, total);
                snprintf(synthetic, total, "@op%s", op_text);
                def->name = synthetic;
                def->name_len = (int)strlen(synthetic);
                break;
            }
            default: break;
        }
    }

    // property accessors inside a class: "def get hp() { ... }" / "def set hp(v) { ... }"
    if (def->name && !check(parser, TK_LPAREN) &&
        ((def->name_len == 3 && memcmp(def->name, "get", 3) == 0) ||
         (def->name_len == 3 && memcmp(def->name, "set", 3) == 0)) &&
        check(parser, TK_IDENT)) {
        Lexer saved_lexer = parser->lexer;
        Token saved_current = parser->current;
        advance(parser);
        char* prop = copy_name(parser, parser->previous);
        if (check(parser, TK_LPAREN)) {
            const char* kind = def->name_len == 3 && def->name[0] == 'g' ? "@get:" : "@set:";
            size_t total = strlen(kind) + strlen(prop) + 1;
            char* synthetic = (char*)mem_alloc(parser->mem, total);
            snprintf(synthetic, total, "%s%s", kind, prop);
            def->name = synthetic;
            def->name_len = (int)strlen(synthetic);
        } else {
            parser->lexer = saved_lexer;
            parser->current = saved_current;
        }
    }

    consume(parser, TK_LPAREN, "expected '(' after the function name");

    while (!check(parser, TK_RPAREN)) {
        // a variadic parameter "...name" or a keyword collector "**name";
        // either one must be the last parameter
        bool is_rest = match(parser, TK_ELLIPSIS);
        bool is_kwargs = !is_rest && match(parser, TK_POW);
        if (!check(parser, TK_IDENT)) {
            parse_error_at(parser, parser->current.line, "expected parameter name");
        }
        advance(parser);
        Node* param = new_node(parser, ND_IDENT);
        param->name = copy_name(parser, parser->previous);
        param->name_len = parser->previous.length;
        param->is_rest = is_rest;
        param->is_kwargs = is_kwargs;
        add_child(parser, def, param);

        if (is_rest || is_kwargs) break;
        if (match(parser, TK_EQ)) {
            // a default value: "def f(a = 5)" (commas separate parameters here)
            parser->no_tuple++;
            param->right = parse_expression(parser);
            parser->no_tuple--;
        }

        if (!match(parser, TK_COMMA)) break;
    }
    consume(parser, TK_RPAREN, "expected ')' after parameters");

    def->then_branch = parse_block(parser);
    return def;
}

static Node* parse_if(Parser* parser) {
    Node* node = new_node(parser, ND_IF);
    node->left = parse_expression(parser);
    expect_colon(parser);
    node->then_branch = parse_block(parser);

    if (check(parser, TK_ELIF)) {
        advance(parser);
        node->else_branch = parse_if(parser);
    } else if (match(parser, TK_ELSE)) {
        expect_colon(parser);
        // "else if" starts a new branch, like in C
        if (check(parser, TK_IF)) {
            advance(parser);
            node->else_branch = parse_if(parser);
        } else {
            node->else_branch = parse_block(parser);
        }
    }
    return node;
}

static Node* parse_while(Parser* parser) {
    Node* node = new_node(parser, ND_WHILE);
    node->left = parse_expression(parser);
    expect_colon(parser);
    node->then_branch = parse_block(parser);
    return node;
}

static Node* parse_for(Parser* parser) {
    Node* node = new_node(parser, ND_FOR);

    node->left = parse_for_target(parser);

    consume(parser, TK_IN, "expected 'in' after loop variable");
    node->right = parse_expression(parser);
    expect_colon(parser);
    node->then_branch = parse_block(parser);
    return node;
}

static Node* parse_return(Parser* parser) {
    Node* node = new_node(parser, ND_RETURN);
    if (!check(parser, TK_SEMI) && !check(parser, TK_RBRACE) && !check(parser, TK_EOF)) {
        node->left = parse_expression(parser);
    }
    expect_semicolon(parser);
    return node;
}

static Node* parse_block(Parser* parser) {
    Node* block = new_node(parser, ND_BLOCK);
    consume(parser, TK_LBRACE, "expected '{' to start a block");

    while (!check(parser, TK_RBRACE)) {
        if (check(parser, TK_EOF)) {
            parse_error_at(parser, parser->current.line, "unexpected end of file, expected '}'");
        }
        Node* statement = parse_statement(parser);
        add_child(parser, block, statement);
    }
    consume(parser, TK_RBRACE, "expected '}' to close the block");
    return block;
}

// Peeks the token after the current one without consuming anything.
static Token peek_token(Parser* parser) {
    Lexer saved = parser->lexer;
    Token saved_current = parser->current;
    Token next = lexer_next(&parser->lexer);
    parser->lexer = saved;
    parser->current = saved_current;
    return next;
}

// A typed declaration looks like "int x = 1;" - a type name followed by an
// identifier. Everything else ("int(42)") stays an ordinary expression.
static bool is_typed_declaration(Parser* parser) {
    if (!check(parser, TK_IDENT)) return false;
    ValueType type;
    if (!type_from_name(parser->current.start, parser->current.length, &type)) return false;
    return peek_token(parser).type == TK_IDENT;
}

static Node* parse_extends(Parser* parser, Node* node);

static Node* parse_class(Parser* parser, bool is_struct) {
    Node* node = new_node(parser, ND_CLASS);
    node->is_mutable = is_struct; // true for "struct", false for "class"

    if (!check(parser, TK_IDENT)) {
        parse_error_at(parser, parser->current.line, "expected a class name");
    }
    advance(parser);
    node->name = copy_name(parser, parser->previous);
    node->name_len = parser->previous.length;
    parse_extends(parser, node);

    consume(parser, TK_LBRACE, "expected '{' after the class name");

    Node* methods = new_node(parser, ND_BLOCK);
    while (!check(parser, TK_RBRACE)) {
        if (check(parser, TK_EOF)) {
            parse_error_at(parser, parser->current.line, "unexpected end of file in a class body");
        }
        if (match(parser, TK_SEMI)) continue; // empty statement
        bool is_static = match(parser, TK_STATIC);
        if (check(parser, TK_DEF)) {
            advance(parser);
            Node* method = parse_def(parser);
            method->is_static = is_static;
            add_child(parser, methods, method);
            continue;
        }
        if (is_static) {
            parse_error_at(parser, parser->current.line, "expected 'def' after 'static'");
        }
        Node* field = parse_statement(parser);
        if (field->type != ND_VAR_DECL && field->type != ND_TYPED_DECL) {
            parse_error_at(parser, field->line, "only fields and methods are allowed in a class body");
        }
        add_child(parser, node, field);
    }
    consume(parser, TK_RBRACE, "expected '}' after the class body");

    node->then_branch = methods;
    return node;
}

// "class Enemy extends Entity"
static Node* parse_extends(Parser* parser, Node* node) {
    if (!check(parser, TK_EXTENDS)) return node;
    advance(parser);
    if (!check(parser, TK_IDENT)) {
        parse_error_at(parser, parser->current.line, "expected the name of the parent class");
    }
    advance(parser);
    node->str_val = copy_name(parser, parser->previous);
    node->str_len = parser->previous.length;
    return node;
}

// switch value { case 1: { } case 2: { } default: { } }
static Node* parse_switch(Parser* parser) {
    Node* node = new_node(parser, ND_SWITCH);
    parser->no_tuple++;
    node->left = parse_expression(parser);
    parser->no_tuple--;
    expect_colon(parser);
    consume(parser, TK_LBRACE, "expected '{' after the switch value");

    while (!check(parser, TK_RBRACE)) {
        if (check(parser, TK_EOF)) {
            parse_error_at(parser, parser->current.line, "unexpected end of file in a switch");
        }
        if (match(parser, TK_SEMI)) continue; // empty statement between cases
        Node* branch = new_node(parser, ND_BLOCK);
        if (match(parser, TK_CASE)) {
            parser->no_tuple++;
            branch->left = parse_expression(parser);
            parser->no_tuple--;
        } else if (match(parser, TK_DEFAULT)) {
            branch->left = NULL; // the default branch
        } else {
            parse_error_at(parser, parser->current.line, "expected 'case' or 'default'");
        }
        expect_colon(parser);
        branch->then_branch = parse_block(parser);
        add_child(parser, node, branch);
    }
    consume(parser, TK_RBRACE, "expected '}' after the switch");
    return node;
}

static Node* parse_typed_decl(Parser* parser, ValueType type) {
    Node* decl = new_node(parser, ND_TYPED_DECL);
    decl->value_type = (int)type;

    int first = 1;
    for (;;) {
        if (!check(parser, TK_IDENT)) {
            parse_error_at(parser, parser->current.line, "expected a variable name");
        }
        advance(parser);
        Node* var = new_node(parser, ND_VAR_DECL);
        var->name = copy_name(parser, parser->previous);
        var->name_len = parser->previous.length;
        var->value_type = (int)type;
        var->is_mutable = true;

        if (match(parser, TK_EQ)) {
            parser->no_tuple++;
            var->right = parse_expression(parser);
            parser->no_tuple--;
        }

        if (first) {
            decl->name = var->name;
            decl->name_len = var->name_len;
            decl->right = var->right;
            first = 0;
        } else {
            add_child(parser, decl, var);
        }

        if (!match(parser, TK_COMMA)) break;
    }
    expect_semicolon(parser);
    return decl;
}

static Node* parse_statement(Parser* parser) {
    if (check(parser, TK_SEMI)) {
        // an empty statement: a lone ';' (the usual statement terminator was
        // already consumed by the previous statement) is a no-op
        advance(parser);
        return new_node(parser, ND_BLOCK);
    }
    if (is_typed_declaration(parser)) {
        ValueType type;
        type_from_name(parser->current.start, parser->current.length, &type);
        advance(parser); // the type name
        return parse_typed_decl(parser, type);
    }
    if (check(parser, TK_LET)) {
        advance(parser);
        return parse_var_decl(parser, false);
    }
    if (check(parser, TK_VAR)) {
        advance(parser);
        return parse_var_decl(parser, true);
    }
    if (check(parser, TK_DEF)) {
        advance(parser);
        Node* def = parse_def(parser);
        if (!def->name) {
            parse_error_at(parser, def->line, "a function needs a name here");
        }
        return def;
    }
    if (check(parser, TK_CLASS)) {
        advance(parser);
        return parse_class(parser, false);
    }
    if (check(parser, TK_STRUCT)) {
        advance(parser);
        return parse_class(parser, true);
    }
    if (check(parser, TK_SWITCH)) {
        advance(parser);
        return parse_switch(parser);
    }
    if (check(parser, TK_LAZY)) {
        advance(parser);
        if (!check(parser, TK_IMPORT)) {
            parse_error_at(parser, parser->current.line, "expected 'import' after 'lazy'");
        }
        advance(parser);
        if (check(parser, TK_STRING)) {
            advance(parser);
            Node* node = new_node(parser, ND_IMPORT);
            node->str_val = copy_name(parser, parser->previous);
            node->str_len = parser->previous.length;
            node->bool_val = true;
            if (match(parser, TK_AS)) {
                if (!check(parser, TK_IDENT)) {
                    parse_error_at(parser, parser->current.line, "expected a name after 'as'");
                }
                advance(parser);
                node->name = copy_name(parser, parser->previous);
                node->name_len = parser->previous.length;
            }
            expect_semicolon(parser);
            return node;
        }
        if (check(parser, TK_IDENT)) {
            advance(parser);
            Node* node = new_node(parser, ND_IMPORT);
            node->str_val = copy_name(parser, parser->previous);
            node->str_len = parser->previous.length;
            node->bool_val = true;
            if (match(parser, TK_AS)) {
                if (!check(parser, TK_IDENT)) {
                    parse_error_at(parser, parser->current.line, "expected a name after 'as'");
                }
                advance(parser);
                node->name = copy_name(parser, parser->previous);
                node->name_len = parser->previous.length;
            }
            expect_semicolon(parser);
            return node;
        }
        parse_error_at(parser, parser->current.line, "expected a file name after 'lazy import'");
    }
    if (check(parser, TK_IMPORT)) {
        advance(parser);
        if (check(parser, TK_STRING)) {
            advance(parser);
            Node* node = new_node(parser, ND_IMPORT);
            node->str_val = copy_name(parser, parser->previous);
            node->str_len = parser->previous.length;
            if (match(parser, TK_AS)) {
                if (!check(parser, TK_IDENT)) {
                    parse_error_at(parser, parser->current.line, "expected a name after 'as'");
                }
                advance(parser);
                node->name = copy_name(parser, parser->previous);
                node->name_len = parser->previous.length;
            }
            expect_semicolon(parser);
            return node;
        }
        if (check(parser, TK_IDENT)) {
            advance(parser);
            Node* node = new_node(parser, ND_IMPORT);
            node->str_val = copy_name(parser, parser->previous);
            node->str_len = parser->previous.length;
            if (match(parser, TK_AS)) {
                if (!check(parser, TK_IDENT)) {
                    parse_error_at(parser, parser->current.line, "expected a name after 'as'");
                }
                advance(parser);
                node->name = copy_name(parser, parser->previous);
                node->name_len = parser->previous.length;
            }
            expect_semicolon(parser);
            return node;
        }
        parse_error_at(parser, parser->current.line, "expected a file name after 'import'");
    }
    if (check(parser, TK_TRY)) {
        advance(parser);
        Node* node = new_node(parser, ND_TRY);
        node->then_branch = parse_block(parser);
        bool has_catch = false;
        bool has_finally = false;
        if (match(parser, TK_CATCH)) {
            has_catch = true;
            // the variable after 'catch' is optional: "catch { ... }"
            if (check(parser, TK_IDENT)) {
                advance(parser);
                node->name = copy_name(parser, parser->previous);
                node->name_len = parser->previous.length;
            }
            node->else_branch = parse_block(parser);
        }
        if (match(parser, TK_FINALLY)) {
            has_finally = true;
            // the finally block is stored as the only child of the try node
            add_child(parser, node, parse_block(parser));
        }
        if (!has_catch && !has_finally) {
            parse_error_at(parser, parser->current.line,
                           "expected 'catch' or 'finally' after the try block");
        }
        return node;
    }
    if (check(parser, TK_THROW)) {
        advance(parser);
        Node* node = new_node(parser, ND_THROW);
        node->right = parse_expression(parser);
        expect_semicolon(parser);
        return node;
    }
    if (check(parser, TK_ENUM)) {
        // enum Name { A, B = 5, C } desugars to a dictionary constant:
        // var Name = {"A": 0, "B": 5, "C": 6} (auto values continue the last)
        advance(parser);
        if (!check(parser, TK_IDENT)) {
            parse_error_at(parser, parser->current.line, "expected a name after 'enum'");
        }
        advance(parser);
        Node* decl = new_node(parser, ND_VAR_DECL);
        decl->is_mutable = false;
        decl->name = copy_name(parser, parser->previous);
        decl->name_len = parser->previous.length;

        Node* dict = new_node(parser, ND_DICT);
        decl->right = dict;
        parser_register_enum(parser, decl->name, decl->name_len);
        consume(parser, TK_LBRACE, "expected '{' after the enum name");

        Node* previous_expr = NULL;
        int64_t previous_int = -1;
        bool previous_is_int = false;
        bool has_payloads = false;
        {
            // prescan: does any member declare a payload "Name(...)"?
            Lexer lx = parser->lexer;
            Token t;
            int brace = 1, paren = 0;
            for (int i = 0; i < 100000 && brace > 0; i++) {
                t = lexer_next(&lx);
                if (t.type == TK_EOF) break;
                if (t.type == TK_LBRACE) brace++;
                else if (t.type == TK_RBRACE) brace--;
                else if (t.type == TK_LPAREN) { if (brace == 1 && paren == 0) has_payloads = true; paren++; }
                else if (t.type == TK_RPAREN) paren--;
            }
        }
        while (!check(parser, TK_RBRACE)) {
            if (check(parser, TK_EOF)) {
                parse_error_at(parser, parser->current.line, "unexpected end of file in enum");
            }
            if (!check(parser, TK_IDENT)) {
                parse_error_at(parser, parser->current.line, "expected a member name in enum");
            }
            advance(parser);
            Node* key = new_node(parser, ND_STRING);
            key->str_val = copy_name(parser, parser->previous);
            key->str_len = parser->previous.length;

            Node* value = NULL;
            if (check(parser, TK_LPAREN)) {
                // a payload member: "Chase(speed)" — the stored value is the
                // one-element list ["Chase"]; State.Chase(2.5) builds
                // ["Chase", 2.5] (see the call transform in parse_postfix)
                advance(parser);
                while (!check(parser, TK_RPAREN)) {
                    if (!check(parser, TK_IDENT)) {
                        parse_error_at(parser, parser->current.line,
                                       "expected a payload name in enum");
                    }
                    advance(parser);
                    if (match(parser, TK_EQ)) (void)parse_expression(parser); // optional default, ignored
                    if (!match(parser, TK_COMMA)) break;
                }
                consume(parser, TK_RPAREN, "expected ')' after the enum payload");
                value = new_node(parser, ND_LIST);
                Node* tag = new_node(parser, ND_STRING);
                tag->str_val = key->str_val;
                tag->str_len = key->str_len;
                add_child(parser, value, tag);
                has_payloads = true;
                previous_is_int = false;
            } else if (match(parser, TK_EQ)) {
                parser->no_tuple++;
                value = parse_expression(parser);
                parser->no_tuple--;
                previous_is_int = (value->type == ND_NUMBER);
                if (previous_is_int) previous_int = value->int_val;
            } else if (!previous_expr && !has_payloads) {
                value = new_node(parser, ND_NUMBER);
                value->int_val = 0;
                previous_is_int = true;
                previous_int = 0;
            } else if (has_payloads) {
                // in a payload enum a bare member is the one-element tag list
                value = new_node(parser, ND_LIST);
                Node* tag = new_node(parser, ND_STRING);
                tag->str_val = key->str_val;
                tag->str_len = key->str_len;
                add_child(parser, value, tag);
                previous_is_int = false;
            } else if (previous_is_int) {
                value = new_node(parser, ND_NUMBER);
                value->int_val = previous_int + 1;
                previous_int += 1;
            } else {
                value = new_node(parser, ND_BINARY);
                value->op = TK_PLUS;
                value->left = previous_expr;
                Node* one = new_node(parser, ND_NUMBER);
                one->int_val = 1;
                value->right = one;
            }
            if (value) previous_expr = value;
            add_child(parser, dict, key);
            add_child(parser, dict, value);
            if (!match(parser, TK_COMMA) && !check(parser, TK_RBRACE)) {
                parse_error_at(parser, parser->current.line, "expected ',' or '}' in enum");
            }
        }
        consume(parser, TK_RBRACE, "expected '}' to close the enum");
        expect_semicolon(parser);
        return decl;
    }
    if (check(parser, TK_IF)) {
        advance(parser);
        return parse_if(parser);
    }
    if (check(parser, TK_WHILE)) {
        advance(parser);
        return parse_while(parser);
    }
    if (check(parser, TK_FOR)) {
        advance(parser);
        return parse_for(parser);
    }
    if (check(parser, TK_RETURN)) {
        advance(parser);
        return parse_return(parser);
    }
    if (check(parser, TK_BREAK)) {
        advance(parser);
        Node* node = new_node(parser, ND_BREAK);
        expect_semicolon(parser);
        return node;
    }
    if (check(parser, TK_CONTINUE)) {
        advance(parser);
        Node* node = new_node(parser, ND_CONTINUE);
        expect_semicolon(parser);
        return node;
    }
    if (check(parser, TK_LBRACE)) {
        return parse_block(parser);
    }

    Node* statement = new_node(parser, ND_EXPR_STMT);
    statement->left = parse_expression(parser);
    expect_semicolon(parser);
    return statement;
}

// ------------------------------------------------------------------
// expressions
// ------------------------------------------------------------------

static Node* parse_or(Parser* parser) {
    Node* left = parse_and(parser);
    while (check(parser, TK_OR) || check(parser, TK_OR_OR)) {
        TokenType op = parser->current.type;
        advance(parser);
        Node* node = new_node(parser, ND_LOGICAL);
        node->op = op;
        node->left = left;
        node->right = parse_and(parser);
        left = node;
    }
    return left;
}

static Node* parse_and(Parser* parser) {
    Node* left = parse_not(parser);
    while (check(parser, TK_AND) || check(parser, TK_AND_AND)) {
        TokenType op = parser->current.type;
        advance(parser);
        Node* node = new_node(parser, ND_LOGICAL);
        node->op = op;
        node->left = left;
        node->right = parse_not(parser);
        left = node;
    }
    return left;
}

static Node* parse_not(Parser* parser) {
    if (check(parser, TK_NOT) || check(parser, TK_BANG)) {
        TokenType op = parser->current.type;
        advance(parser);
        Node* node = new_node(parser, ND_UNARY);
        node->op = op;
        node->right = parse_not(parser);
        return node;
    }
    return parse_comparison(parser);
}

static Node* parse_comparison(Parser* parser) {
    if (check(parser, TK_EQ)) {
        parse_error_at(parser, parser->current.line,
                       "use '==' to compare two values, '=' assigns a value");
    }
    Node* left = parse_bitor(parser);
    while (check(parser, TK_EQ_EQ) || check(parser, TK_NE) || check(parser, TK_LT) ||
           check(parser, TK_LE) || check(parser, TK_GT) || check(parser, TK_GE) ||
           check(parser, TK_IN)) {
        TokenType op = parser->current.type;
        advance(parser);
        Node* node = new_node(parser, ND_BINARY);
        node->op = op;
        node->left = left;
        node->right = parse_bitor(parser);
        left = node;
    }
    return left;
}

static Node* parse_bitor(Parser* parser) {
    Node* left = parse_bitxor(parser);
    while (check(parser, TK_PIPE)) {
        advance(parser);
        Node* node = new_node(parser, ND_BINARY);
        node->op = TK_PIPE;
        node->left = left;
        node->right = parse_bitxor(parser);
        left = node;
    }
    return left;
}

static Node* parse_bitxor(Parser* parser) {
    Node* left = parse_bitand(parser);
    while (check(parser, TK_CARET)) {
        advance(parser);
        Node* node = new_node(parser, ND_BINARY);
        node->op = TK_CARET;
        node->left = left;
        node->right = parse_bitand(parser);
        left = node;
    }
    return left;
}

static Node* parse_bitand(Parser* parser) {
    Node* left = parse_shift(parser);
    while (check(parser, TK_AMP)) {
        advance(parser);
        Node* node = new_node(parser, ND_BINARY);
        node->op = TK_AMP;
        node->left = left;
        node->right = parse_shift(parser);
        left = node;
    }
    return left;
}

static Node* parse_shift(Parser* parser) {
    Node* left = parse_term(parser);
    while (check(parser, TK_SHL) || check(parser, TK_SHR)) {
        TokenType op = parser->current.type;
        advance(parser);
        Node* node = new_node(parser, ND_BINARY);
        node->op = op;
        node->left = left;
        node->right = parse_term(parser);
        left = node;
    }
    return left;
}

static Node* parse_term(Parser* parser) {
    Node* left = parse_factor(parser);
    while (check(parser, TK_PLUS) || check(parser, TK_MINUS) || check(parser, TK_DASH_DOLLAR)) {
        // -$flag suffix on the expression so far:
        //   -$ex  disable binary exceptions (no rounding cleanup)
        //   -$noE print floats without scientific 'e' shortening
        if (check(parser, TK_DASH_DOLLAR)) {
            advance(parser);
            if (!check(parser, TK_IDENT)) {
                parse_error_at(parser, parser->current.line,
                               "expected a flag name after '-$' (ex or noE)");
            }
            Token flag = parser->current;
            advance(parser);
            Node* node = NULL;
            if (flag.length == 2 && memcmp(flag.start, "ex", 2) == 0) {
                node = new_node(parser, ND_NO_EX);
            } else if (flag.length == 3 && memcmp(flag.start, "noE", 3) == 0) {
                node = new_node(parser, ND_NO_E);
            } else {
                char* name = copy_name(parser, flag);
                parse_error_at(parser, flag.line, "unknown flag '-$%s' (expected ex or noE)", name);
            }
            node->left = left;
            return node;
        }
        TokenType op = parser->current.type;
        advance(parser);
        Node* node = new_node(parser, ND_BINARY);
        node->op = op;
        node->left = left;
        node->right = parse_factor(parser);
        left = node;
    }
    return left;
}

static Node* parse_pow(Parser* parser) {
    // right-associative: 2 ** 3 ** 2 == 2 ** (3 ** 2)
    Node* left = parse_unary(parser);
    if (check(parser, TK_POW)) {
        advance(parser);
        Node* node = new_node(parser, ND_BINARY);
        node->op = TK_POW;
        node->left = left;
        node->right = parse_pow(parser);
        return node;
    }
    return left;
}

static Node* parse_factor(Parser* parser) {
    Node* left = parse_pow(parser);
    while (check(parser, TK_STAR) || check(parser, TK_SLASH) ||
           check(parser, TK_PERCENT)) {
        TokenType op = parser->current.type;
        advance(parser);
        Node* node = new_node(parser, ND_BINARY);
        node->op = op;
        node->left = left;
        node->right = parse_unary(parser);
        left = node;
    }
    return left;
}

static Node* parse_unary(Parser* parser) {
    if (check(parser, TK_INC) || check(parser, TK_DEC)) {
        TokenType op = parser->current.type;
        advance(parser);
        Node* node = new_node(parser, ND_UNARY);
        node->op = op;
        node->right = parse_unary(parser);
        node->is_prefix = true;
        return node;
    }
    if (check(parser, TK_MINUS) || check(parser, TK_PLUS)) {
        TokenType op = parser->current.type;
        advance(parser);
        Node* node = new_node(parser, ND_UNARY);
        node->op = op;
        node->right = parse_unary(parser);
        return node;
    }
    return parse_postfix(parser);
}

// Time-unit string literal: s"20", ms"500", m"20", h"1.5" ->
// a plain string that starts with the unit ("s20", "ms500", ...).
static bool is_time_unit_name(const Token* token) {
    if (token->type != TK_IDENT) return false;
    if (token->length == 1)
        return token->start[0] == 's' || token->start[0] == 'm' || token->start[0] == 'h';
    return token->length == 2 && token->start[0] == 'm' && token->start[1] == 's';
}

static bool try_parse_unit_string(Parser* parser, Node** out) {
    if (!is_time_unit_name(&parser->current)) return false;
    Lexer saved_lexer = parser->lexer;
    Token saved_current = parser->current;
    Token unit_tok = parser->current;
    advance(parser);
    if (!check(parser, TK_STRING) || parser->current.is_fstring) {
        parser->lexer = saved_lexer;
        parser->current = saved_current;
        return false;
    }
    Token text_tok = parser->current;
    advance(parser);
    int total = unit_tok.length + text_tok.length;
    char* value = (char*)mem_alloc(parser->mem, (size_t)total + 1);
    memcpy(value, unit_tok.start, (size_t)unit_tok.length);
    memcpy(value + unit_tok.length, text_tok.start, (size_t)text_tok.length);
    value[total] = '\0';
    Node* node = new_node(parser, ND_STRING);
    node->str_val = value;
    node->str_len = total;
    node->line = unit_tok.line;
    *out = node;
    return true;
}

// Parses a single call argument. Detects "name = <ident>" pattern which marks
// the call result to be assigned to the named variable (e.g. math.pi(8, name=p)).
// Also handles pyparse modes: "file, <path>" / "lib, <path>" and the legacy "file\"<path>\"".
static Node* parse_call_arg(Parser* parser) {
    Node* unit_string = NULL;
    if (try_parse_unit_string(parser, &unit_string)) return unit_string;
    if (check(parser, TK_FILE) || check(parser, TK_LIB)) {
        Token mode_tok = parser->current;
        advance(parser);
        Node* node = new_node(parser, ND_PYPARSE_ARG);
        node->name = mem_strndup(parser->mem, mode_tok.start, (size_t)mode_tok.length);
        node->name_len = mode_tok.length;
        node->line = mode_tok.line;
        if (match(parser, TK_COMMA)) {
            // pyparse.get(file, r"c:\path\script.py")
            node->right = parse_expression(parser);
            return node;
        }
        // legacy form: file"c:\path\script.py"
        if (!check(parser, TK_STRING)) {
            parse_error_at(parser, parser->current.line, "expected a string after 'file' or 'lib'");
        }
        Token path_tok = parser->current;
        advance(parser);
        node->str_val = copy_name(parser, path_tok);
        node->str_len = path_tok.length;
        return node;
    }
    if (check(parser, TK_IDENT)) {
        // Save state in case the "name = <ident>" pattern doesn't match.
        Lexer saved_lexer = parser->lexer;
        Token saved_current = parser->current;

        Token name_tok = parser->current;
        if (name_tok.length == 4 && memcmp(name_tok.start, "name", 4) == 0) {
            advance(parser); // consume "name"
            if (check(parser, TK_EQ)) {
                advance(parser); // consume "="
                if (check(parser, TK_IDENT)) {
                    Token var_tok = parser->current;
                    advance(parser); // consume variable name
                    Node* arg = new_node(parser, ND_CALL_ARG);
                    arg->name = mem_strndup(parser->mem, var_tok.start, (size_t)var_tok.length);
                    arg->name_len = var_tok.length;
                    arg->line = var_tok.line;
                    return arg;
                }
            }
        }
        // Pattern didn't match: restore and fall back to a normal expression.
        parser->lexer = saved_lexer;
        parser->current = saved_current;
    }
    if (check(parser, TK_IDENT)) {
        // a named argument: "name = expression" (but not "==")
        Lexer saved_lexer = parser->lexer;
        Token saved_current = parser->current;
        Token name_tok = parser->current;
        advance(parser);
        if (check(parser, TK_EQ)) {
            advance(parser);
            Node* arg = new_node(parser, ND_KW_ARG);
            arg->name = copy_name(parser, name_tok);
            arg->name_len = name_tok.length;
            arg->right = parse_expression(parser);
            return arg;
        }
        parser->lexer = saved_lexer;
        parser->current = saved_current;
    }
    return parse_expression(parser);
}

// A call argument with tuple assignments suppressed, so "f(a, b = 2)" keeps
// parsing as two arguments (the second one named) and not as a tuple.
static Node* parse_call_arg_guarded(Parser* parser) {
    parser->no_tuple++;
    Node* arg = parse_call_arg(parser);
    parser->no_tuple--;
    return arg;
}

static Node* parse_postfix(Parser* parser) {
    Node* expr = parse_primary(parser);

    for (;;) {
        if (check(parser, TK_LPAREN)) {
            advance(parser);
            Node* call = new_node(parser, ND_CALL);
            call->left = expr;
            if (!check(parser, TK_RPAREN)) {
                for (;;) {
                    add_child(parser, call, parse_call_arg_guarded(parser));
                    if (!match(parser, TK_COMMA)) break;
                    if (check(parser, TK_RPAREN)) break; // trailing comma
                }
            }
            consume(parser, TK_RPAREN, "expected ')' after arguments");
            if (expr->type == ND_FIELD && expr->left->type == ND_IDENT &&
                parser_is_enum(parser, expr->left->name, expr->left->name_len)) {
                // an enum payload constructor: State.Chase(2.5) -> ["Chase", 2.5]
                Node* list = new_node(parser, ND_LIST);
                Node* tag = new_node(parser, ND_STRING);
                tag->str_val = expr->name;
                tag->str_len = expr->name_len;
                add_child(parser, list, tag);
                for (int i = 0; i < call->child_count; i++) add_child(parser, list, call->children[i]);
                expr = list;
            } else {
                expr = call;
            }
            continue;
        }
        if (check(parser, TK_LBRACKET)) {
            advance(parser);
            parser->no_tuple++;
            // a slice "value[start:end:step]" keeps its three parts (nil for
            // the omitted ones) as the children of the index node
            Node* first = NULL;
            if (!check(parser, TK_COLON)) {
                first = parse_expression(parser);
            }
            if (match(parser, TK_COLON)) {
                Node* slice = new_node(parser, ND_INDEX);
                slice->left = expr;
                add_child(parser, slice, first ? first : new_node(parser, ND_NIL));
                Node* last = NULL;
                if (!check(parser, TK_COLON) && !check(parser, TK_RBRACKET)) {
                    last = parse_expression(parser);
                }
                add_child(parser, slice, last ? last : new_node(parser, ND_NIL));
                Node* step = NULL;
                if (match(parser, TK_COLON) && !check(parser, TK_RBRACKET)) {
                    step = parse_expression(parser);
                }
                add_child(parser, slice, step ? step : new_node(parser, ND_NIL));
                consume(parser, TK_RBRACKET, "expected ']' after slice");
                expr = slice;
            } else {
                Node* index = new_node(parser, ND_INDEX);
                index->left = expr;
                index->right = first;
                consume(parser, TK_RBRACKET, "expected ']' after index");
                expr = index;
            }
            parser->no_tuple--;
            continue;
        }
        if (check(parser, TK_DOT) || check(parser, TK_OPT_DOT)) {
            advance(parser);
            bool optional = parser->previous.type == TK_OPT_DOT;
            if (optional && check(parser, TK_LPAREN)) {
                // fn?.() - call the value itself when it is not nil
                advance(parser);
                Node* call = new_node(parser, ND_CALL);
                call->left = expr;
                call->is_optional = true;
                if (!check(parser, TK_RPAREN)) {
                    for (;;) {
                        add_child(parser, call, parse_call_arg_guarded(parser));
                        if (!match(parser, TK_COMMA)) break;
                        if (check(parser, TK_RPAREN)) break; // trailing comma
                    }
                }
                consume(parser, TK_RPAREN, "expected ')' after arguments");
                expr = call;
                continue;
            }
            if (optional && check(parser, TK_LBRACKET)) {
                // value?.[index]
                advance(parser);
                Node* index = new_node(parser, ND_INDEX);
                index->left = expr;
                index->is_optional = true;
                parser->no_tuple++;
                index->right = parse_expression(parser);
                parser->no_tuple--;
                consume(parser, TK_RBRACKET, "expected ']' after index");
                expr = index;
                continue;
            }
            if (!check(parser, TK_IDENT)) {
                parse_error_at(parser, parser->current.line,
                               optional ? "expected a name after '?.'" : "expected a name after '.'");
            }
            advance(parser);
            char* member_name = copy_name(parser, parser->previous);
            int member_length = parser->previous.length;

            if (check(parser, TK_LPAREN)) {
                // a method call
                advance(parser);
                Node* method = new_node(parser, ND_METHOD);
                method->left = expr;
                method->name = member_name;
                method->name_len = member_length;
                method->is_optional = optional;

        if (!check(parser, TK_RPAREN)) {
            for (;;) {
                add_child(parser, method, parse_call_arg_guarded(parser));
                if (!match(parser, TK_COMMA)) break;
                if (check(parser, TK_RPAREN)) break; // trailing comma
            }
        }
        consume(parser, TK_RPAREN, "expected ')' after the method arguments");
        if (!optional && expr->type == ND_IDENT &&
            parser_is_enum(parser, expr->name, expr->name_len)) {
            // an enum payload constructor written as a "method" call on the
            // enum namespace: State.Chase(2.5) -> ["Chase", 2.5]
            Node* list = new_node(parser, ND_LIST);
            Node* tag = new_node(parser, ND_STRING);
            tag->str_val = member_name;
            tag->str_len = member_length;
            add_child(parser, list, tag);
            for (int i = 0; i < method->child_count; i++) add_child(parser, list, method->children[i]);
            expr = list;
        } else {
            expr = method;
        }
    } else {
                // a field access
                Node* field = new_node(parser, ND_FIELD);
                field->left = expr;
                field->name = member_name;
                field->name_len = member_length;
                field->is_optional = optional;
                expr = field;
            }
            continue;
        }
        // a postfix ++/-- must stay on the same line, otherwise a prefix
        // "--c" starting the next statement would be eaten as a postfix
        // decrement of the previous line's last expression
        if ((check(parser, TK_INC) || check(parser, TK_DEC)) &&
            parser->current.line == parser->previous.line) {
            Node* node = new_node(parser, ND_UNARY);
            node->op = parser->current.type;
            advance(parser);
            node->right = expr;
            node->is_prefix = false;
            expr = node;
            continue;
        }
        break;
    }
    return expr;
}

// Parses an expression that comes from an f-string.
static Node* parse_sub_expression(Parser* parser, const char* text, int length, int line) {
    char* source = mem_strndup(parser->mem, text, (size_t)length);

    Parser sub;
    memset(&sub, 0, sizeof(sub));
    sub.mem = parser->mem;
    lexer_init(&sub.lexer, source, parser->mem);
    sub.current = lexer_next(&sub.lexer);
    sub.had_error = false;

    if (setjmp(sub.error_jump) != 0) {
        parse_error_at(parser, line, "invalid expression inside the f-string");
    }

    Node* expression = parse_expression(&sub);
    if (sub.current.type != TK_EOF) {
        parse_error_at(parser, line, "unexpected tokens inside the f-string");
    }
    return expression;
}

// Converts the doubled braces of an f-string into single ones.
static char* unescape_braces(Parser* parser, const char* text, int length) {
    char* buffer = (char*)mem_alloc(parser->mem, (size_t)length + 1);
    size_t out = 0;
    for (int i = 0; i < length; i++) {
        if (text[i] == '{' && i + 1 < length && text[i + 1] == '{') {
            buffer[out++] = '{';
            i++;
            continue;
        }
        if (text[i] == '}' && i + 1 < length && text[i + 1] == '}') {
            buffer[out++] = '}';
            i++;
            continue;
        }
        buffer[out++] = text[i];
    }
    buffer[out] = '\0';
    return buffer;
}

// Builds the parts of an f-string: the literal text and the expressions.
static Node* parse_fstring(Parser* parser, Token* token) {
    Node* node = new_node(parser, ND_FSTRING);
    const char* text = token->start;
    int length = token->length;
    int position = 0;
    int literal_start = 0;

    while (position < length) {
        char c = text[position];

        if (c == '{' && position + 1 < length && text[position + 1] == '{') {
            // "{{" is a literal "{"
            position += 2;
            continue;
        }
        if (c == '}' && position + 1 < length && text[position + 1] == '}') {
            position += 2;
            continue;
        }
        if (c != '{') {
            position++;
            continue;
        }

        // the literal part before the expression
        if (position > literal_start) {
            char* raw = lexer_unescape(parser->mem, text + literal_start, position - literal_start);
            char* literal = unescape_braces(parser, raw, (int)strlen(raw));
            Node* part = new_node(parser, ND_STRING);
            part->str_val = literal;
            part->str_len = (int)strlen(literal);
            add_child(parser, node, part);
        }

        // find the matching "}"
        int depth = 1;
        int scan = position + 1;
        int spec_start = -1;
        while (scan < length && depth > 0) {
            if (text[scan] == '{') depth++;
            else if (text[scan] == '}') {
                depth--;
                if (depth == 0) break;
            } else if (text[scan] == ':' && depth == 1 && spec_start < 0) {
                spec_start = scan;
            }
            scan++;
        }
        if (scan >= length) {
            parse_error_at(parser, token->line, "unterminated expression inside the f-string");
        }

        int expression_end = (spec_start >= 0) ? spec_start : scan;
        Node* expression = parse_sub_expression(parser, text + position + 1,
                                                 expression_end - position - 1, token->line);

        Node* part = new_node(parser, ND_INTERP);
        part->left = expression;
        if (spec_start >= 0) {
            part->str_val = mem_strndup(parser->mem, text + spec_start + 1,
                                          (size_t)(scan - spec_start - 1));
            part->str_len = scan - spec_start - 1;
        }
        add_child(parser, node, part);

        position = scan + 1;
        literal_start = position;
    }

    // the rest of the string
    if (length > literal_start) {
        char* raw = lexer_unescape(parser->mem, text + literal_start, length - literal_start);
        char* literal = unescape_braces(parser, raw, (int)strlen(raw));
        Node* part = new_node(parser, ND_STRING);
        part->str_val = literal;
        part->str_len = (int)strlen(literal);
        add_child(parser, node, part);
    }

    return node;
}

static Node* parse_primary(Parser* parser) {
    if (check(parser, TK_DEF)) {
        advance(parser);
        return parse_def(parser);
    }

    if (check(parser, TK_YIELD)) {
        advance(parser);
        Node* node = new_node(parser, ND_YIELD);
        if (!check(parser, TK_SEMI) && !check(parser, TK_RBRACE) &&
            !check(parser, TK_RPAREN) && !check(parser, TK_COMMA) &&
            !check(parser, TK_RBRACKET) && !check(parser, TK_EOF)) {
            node->right = parse_expression(parser);
        }
        return node;
    }

    {
        Node* unit_string = NULL;
        if (try_parse_unit_string(parser, &unit_string)) return unit_string;
    }

    if (check(parser, TK_IDENT)) {
        advance(parser);
        Node* node = new_node(parser, ND_IDENT);
        node->name = copy_name(parser, parser->previous);
        node->name_len = parser->previous.length;
        return node;
    }

    if (check(parser, TK_INT)) {
        advance(parser);
        Node* node = new_node(parser, ND_NUMBER);
        node->int_val = parser->previous.int_val;
        return node;
    }

    if (check(parser, TK_FLOAT)) {
        advance(parser);
        Node* node = new_node(parser, ND_FLOAT);
        node->float_val = parser->previous.float_val;
        return node;
    }

    if (check(parser, TK_STRING)) {
        advance(parser);
        if (parser->previous.is_fstring) {
            return parse_fstring(parser, &parser->previous);
        }
        Node* node = new_node(parser, ND_STRING);
        node->str_val = copy_name(parser, parser->previous);
        node->str_len = parser->previous.length;
        return node;
    }

    /* pyparse.get(file"...") / pyparse.get(lib"...") */
    if (check(parser, TK_FILE) || check(parser, TK_LIB)) {
        Token mode_tok = parser->current;
        advance(parser);
        if (!check(parser, TK_STRING)) {
            parse_error_at(parser, parser->current.line, "expected a string after 'file' or 'lib'");
        }
        Token path_tok = parser->current;
        advance(parser);
        Node* node = new_node(parser, ND_PYPARSE_ARG);
        node->name = mem_strndup(parser->mem, mode_tok.start, (size_t)mode_tok.length);
        node->name_len = mode_tok.length;
        node->str_val = copy_name(parser, path_tok);
        node->str_len = path_tok.length;
        return node;
    }

    if (check(parser, TK_TRUE) || check(parser, TK_FALSE)) {
        bool value = check(parser, TK_TRUE);
        advance(parser);
        Node* node = new_node(parser, ND_BOOL);
        node->bool_val = value;
        return node;
    }

    if (check(parser, TK_NIL)) {
        advance(parser);
        return new_node(parser, ND_NIL);
    }

    if (match(parser, TK_LPAREN)) {
        parser->no_tuple++;
        Node* expr = parse_expression(parser);
        parser->no_tuple--;
        consume(parser, TK_RPAREN, "expected ')' after expression");
        return expr;
    }

    if (match(parser, TK_LBRACKET)) {
        parser->no_tuple++;
        if (match(parser, TK_RBRACKET)) {
            parser->no_tuple--;
            return new_node(parser, ND_LIST);
        }
        Node* first = parse_expression(parser);
        if (check(parser, TK_FOR)) {
            // a comprehension: "[expr for x in xs if cond]"
            Node* comp = new_node(parser, ND_COMPREHENSION);
            comp->left = first;
            while (check(parser, TK_FOR)) {
                add_child(parser, comp, parse_comp_clause(parser));
            }
            parser->no_tuple--;
            consume(parser, TK_RBRACKET, "expected ']' after the comprehension");
            return comp;
        }
        Node* node = new_node(parser, ND_LIST);
        add_child(parser, node, first);
        while (match(parser, TK_COMMA)) {
            if (check(parser, TK_RBRACKET)) break; // trailing comma: "[1, 2, 3,]"
            add_child(parser, node, parse_expression(parser));
        }
        parser->no_tuple--;
        consume(parser, TK_RBRACKET, "expected ']' after list literal");
        return node;
    }

    if (match(parser, TK_LBRACE)) {
        parser->no_tuple++;
        if (match(parser, TK_RBRACE)) {
            parser->no_tuple--;
            return new_node(parser, ND_DICT);
        }
        Node* node = new_node(parser, ND_DICT);
        int pairs = 0;
        for (;;) {
            Node* key = parse_expression(parser);
            if (!check(parser, TK_COLON)) {
                // shorthand "{name, hp}" = {"name": name, "hp": hp}
                if (key->type != ND_IDENT) {
                    parse_error_at(parser, parser->current.line,
                                   "expected ':' after the dictionary key");
                }
                Node* skey = new_node(parser, ND_STRING);
                skey->str_val = key->name;
                skey->str_len = key->name_len;
                add_child(parser, node, skey);
                add_child(parser, node, key);
            } else {
                advance(parser);
                Node* value = parse_expression(parser);
                if (pairs == 0 && check(parser, TK_FOR)) {
                    // a dictionary comprehension: "{k: v for x in xs}"
                    Node* comp = new_node(parser, ND_DICT_COMP);
                    comp->left = key;
                    comp->right = value;
                    while (check(parser, TK_FOR)) {
                        add_child(parser, comp, parse_comp_clause(parser));
                    }
                    parser->no_tuple--;
                    consume(parser, TK_RBRACE, "expected '}' after the comprehension");
                    return comp;
                }
                add_child(parser, node, key);
                add_child(parser, node, value);
            }
            pairs++;
            if (!match(parser, TK_COMMA)) break;
            if (check(parser, TK_RBRACE)) break; // trailing comma: "{\"a\": 1,}"
        }
        parser->no_tuple--;
        consume(parser, TK_RBRACE, "expected '}' after the dictionary literal");
        return node;
    }

    parse_error_at(parser, parser->current.line, "unexpected token '%s'",
                   token_type_name(parser->current.type));
    return NULL;
}

// A short lambda: "x -> expr", "(x, y) -> expr", "() -> expr". The body is a
// single expression, wrapped into a one-statement "return" block.
static Node* parse_lambda(Parser* parser) {
    Node* def = new_node(parser, ND_DEF);
    if (check(parser, TK_IDENT)) {
        advance(parser);
        Node* param = new_node(parser, ND_IDENT);
        param->name = copy_name(parser, parser->previous);
        param->name_len = parser->previous.length;
        add_child(parser, def, param);
    } else {
        consume(parser, TK_LPAREN, "expected '(' in the lambda");
        while (!check(parser, TK_RPAREN)) {
            if (!check(parser, TK_IDENT)) {
                parse_error_at(parser, parser->current.line, "expected a lambda parameter");
            }
            advance(parser);
            Node* param = new_node(parser, ND_IDENT);
            param->name = copy_name(parser, parser->previous);
            param->name_len = parser->previous.length;
            add_child(parser, def, param);
            if (!match(parser, TK_COMMA)) break;
        }
        consume(parser, TK_RPAREN, "expected ')' after the lambda parameters");
    }
    consume(parser, TK_ARROW, "expected '->' in the lambda");
    Node* body_expr = parse_expression(parser);
    Node* ret = new_node(parser, ND_RETURN);
    ret->left = body_expr;
    Node* block = new_node(parser, ND_BLOCK);
    add_child(parser, block, ret);
    def->then_branch = block;
    return def;
}

// condition ? value_if_true : value_if_false
// left ?? right is the nil-coalescing operator: right when left is nil
static Node* parse_ternary(Parser* parser) {
    Node* condition = scan_lambda_ahead(parser) ? parse_lambda(parser) : parse_or(parser);

    if (check(parser, TK_COALESCE)) {
        advance(parser);
        Node* node = new_node(parser, ND_COALESCE);
        node->left = condition;
        node->right = parse_ternary(parser);
        return node;
    }

    if (!check(parser, TK_QUESTION)) return condition;

    advance(parser);
    Node* node = new_node(parser, ND_TERNARY);
    node->left = condition;
    node->right = parse_ternary(parser);
    consume(parser, TK_COLON, "expected ':' in the ternary expression");
    node->then_branch = parse_ternary(parser);
    return node;
}

static Node* parse_expression(Parser* parser) {
    Node* expr = parse_ternary(parser);

    // a tuple assignment: "a, b = b, a" (suppressed inside call arguments
    // and literals, where a comma separates items instead)
    if (parser->no_tuple == 0 && check(parser, TK_COMMA) && scan_tuple_assign_ahead(parser)) {
        Node* pattern = new_node(parser, ND_LIST);
        add_child(parser, pattern, expr);
        while (match(parser, TK_COMMA)) {
            add_child(parser, pattern, parse_pattern_target(parser));
        }
        consume(parser, TK_EQ, "expected '=' in the tuple assignment");
        Node* assign = new_node(parser, ND_ASSIGN);
        assign->left = pattern;
        assign->right = parse_expression(parser);
        if (check(parser, TK_COMMA)) {
            Node* list = new_node(parser, ND_LIST);
            add_child(parser, list, assign->right);
            while (match(parser, TK_COMMA)) {
                add_child(parser, list, parse_expression(parser));
            }
            assign->right = list;
        }
        return assign;
    }

    if (check(parser, TK_EQ)) {
        advance(parser);
        Node* assign = new_node(parser, ND_ASSIGN);
        assign->left = expr;
        assign->right = parse_expression(parser);
        return assign;
    }

    if (check(parser, TK_PLUS_EQ) || check(parser, TK_MINUS_EQ) || check(parser, TK_STAR_EQ) ||
        check(parser, TK_SLASH_EQ) || check(parser, TK_PERCENT_EQ) || check(parser, TK_AMP_EQ) ||
        check(parser, TK_PIPE_EQ) || check(parser, TK_CARET_EQ) || check(parser, TK_SHL_EQ) ||
        check(parser, TK_SHR_EQ) || check(parser, TK_POW_EQ)) {
        TokenType op = parser->current.type;
        advance(parser);
        Node* augment = new_node(parser, ND_AUG_ASSIGN);
        switch (op) {
            case TK_PLUS_EQ:   augment->op = TK_PLUS;    break;
            case TK_MINUS_EQ:  augment->op = TK_MINUS;   break;
            case TK_STAR_EQ:   augment->op = TK_STAR;    break;
            case TK_SLASH_EQ:  augment->op = TK_SLASH;   break;
            case TK_AMP_EQ:    augment->op = TK_AMP;     break;
            case TK_PIPE_EQ:   augment->op = TK_PIPE;    break;
            case TK_CARET_EQ:  augment->op = TK_CARET;   break;
            case TK_SHL_EQ:    augment->op = TK_SHL;     break;
            case TK_SHR_EQ:    augment->op = TK_SHR;     break;
            case TK_POW_EQ:    augment->op = TK_POW;     break;
            default:           augment->op = TK_PERCENT; break;
        }
        augment->left = expr;
        augment->right = parse_expression(parser);
        return augment;
    }

    return expr;
}

// ------------------------------------------------------------------
// entry point
// ------------------------------------------------------------------

Node* parser_parse(Parser* parser, MemSystem* mem, const char* source) {
    parser->mem = mem;
    if (parser->file[0] == '\0') snprintf(parser->file, sizeof(parser->file), "<script>");
    parser->had_error = false;
    lexer_init(&parser->lexer, source, mem);

    parser->current = lexer_next(&parser->lexer);

    if (setjmp(parser->error_jump) != 0) {
        return NULL;
    }

    Node* program = new_node(parser, ND_BLOCK);
    while (!check(parser, TK_EOF)) {
        Node* statement = parse_statement(parser);
        add_child(parser, program, statement);
    }
    // a lexer error surfaces as TK_EOF, so an empty program would look
    // valid; propagate it so callers fail (and exit nonzero) instead
    if (parser->lexer.had_error) {
        parser->had_error = true;
        return NULL;
    }
    return program;
}

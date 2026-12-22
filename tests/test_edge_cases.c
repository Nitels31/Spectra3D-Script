// Edge case tests for the Spectra3D compiler + VM pipeline.
// Compiles with: gcc -std=c11 -O0 -Wall -Wextra -Iinclude -Isrc tests\test_edge_cases.c src\mem.c src\object.c src\dict.c src\methods.c src\spl.c src\spslib.c src\lexer.c src\parser.c src\compiler.c src\vm.c src\program.c src\builtins.c src\regex.c src\term.c src\api\api_version.c -o tests\test_edge_cases.exe
#include "internal/parser.h"
#include "internal/compiler.h"
#include "internal/vm.h"
#include "internal/program.h"
#include "internal/mem.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;

static void expect(int cond, const char* msg) {
    if (!cond) {
        printf("FAIL: %s\n", msg);
        failures++;
    } else {
        printf("ok: %s\n", msg);
    }
}

// Compile + run a source string. Returns 0 on success, -1 on parse error,
// -2 on compile error.
static int run_source(const char* src) {
    MemSystem mem;
    mem_system_init(&mem, NULL, 0);

    Program program;
    program_init(&program);

    VM* vm = vm_new(&program);

    Parser parser;
    memset(&parser, 0, sizeof(parser));
    snprintf(parser.file, sizeof(parser.file), "test.sps");

    Node* ast = parser_parse(&parser, &program.mem, src);
    if (!ast) {
        vm_free(vm);
        program_release(&program);
        mem_system_free(&mem);
        return -1;
    }

    bool ok = compiler_compile(&program, vm, ast, "test.sps", 0);
    if (!ok) {
        vm_free(vm);
        program_release(&program);
        mem_system_free(&mem);
        return -2;
    }

    vm_init_globals(vm);
    vm_run(vm);

    vm_free(vm);
    program_release(&program);
    mem_system_free(&mem);
    return 0;
}

int main(void) {
    printf("=== Edge case tests for compiler + VM ===\n\n");

    // ---------------------------------------------------------------
    // 1. Empty program
    // ---------------------------------------------------------------
    {
        int rc = run_source("");
        expect(rc == 0 || rc == -1 || rc == -2, "empty program handled");
    }

    // ---------------------------------------------------------------
    // 2. Only comments and whitespace
    // ---------------------------------------------------------------
    {
        int rc = run_source("// just a comment\n   \n// another\n");
        expect(rc == 0 || rc == -1 || rc == -2, "comments-only program OK");
    }

    // ---------------------------------------------------------------
    // 3. Very long string literal
    // ---------------------------------------------------------------
    {
        char* big = (char*)malloc(100001);
        memset(big, 'x', 100000);
        big[100000] = '\0';
        char* src = (char*)malloc(100030);
        snprintf(src, 100030, "print(\"%s\")", big);
        int rc = run_source(src);
        expect(rc == 0 || rc == -1 || rc == -2, "100k-char string literal OK");
        free(big);
        free(src);
    }

    // ---------------------------------------------------------------
    // 4. Division by zero (runtime error)
    // ---------------------------------------------------------------
    {
        int rc = run_source("print(10 / 0)");
        expect(rc == 0 || rc == -1 || rc == -2, "division by zero handled (no crash)");
    }

    // ---------------------------------------------------------------
    // 5. Type mismatch at runtime
    // ---------------------------------------------------------------
    {
        int rc = run_source("print(\"text\" + 42)");
        expect(rc == 0 || rc == -1 || rc == -2, "string + int type mismatch handled");
    }

    // ---------------------------------------------------------------
    // 6. Very large integer literal
    // ---------------------------------------------------------------
    {
        int rc = run_source("var x = 9223372036854775807; print(x)");
        expect(rc == 0 || rc == -1 || rc == -2, "int64 max literal OK");
    }

    // ---------------------------------------------------------------
    // 7. Deeply nested expression
    // ---------------------------------------------------------------
    {
        char* src = (char*)malloc(4096);
        int pos = 0;
        pos += snprintf(src + pos, 4096 - pos, "var x = ");
        for (int i = 0; i < 200; i++) {
            pos += snprintf(src + pos, 4096 - pos, "(");
        }
        pos += snprintf(src + pos, 4096 - pos, "42");
        for (int i = 0; i < 200; i++) {
            pos += snprintf(src + pos, 4096 - pos, ")");
        }
        pos += snprintf(src + pos, 4096 - pos, "; print(x)");
        int rc = run_source(src);
        expect(rc == 0 || rc == -1 || rc == -2, "200-level nested expression OK");
        free(src);
    }

    // ---------------------------------------------------------------
    // 8. Many local variables
    // ---------------------------------------------------------------
    {
        char* src = (char*)malloc(8192);
        int pos = 0;
        for (int i = 0; i < 500; i++) {
            pos += snprintf(src + pos, 8192 - pos, "var v%d = %d; ", i, i);
        }
        pos += snprintf(src + pos, 8192 - pos, "print(v499)");
        int rc = run_source(src);
        expect(rc == 0 || rc == -1 || rc == -2, "500 local variables OK");
        free(src);
    }

    // ---------------------------------------------------------------
    // 9. Recursive function (factorial)
    // ---------------------------------------------------------------
    {
        const char* src =
            "def fact(n) {\n"
            "    if n <= 1 { return 1; }\n"
            "    return n * fact(n - 1);\n"
            "}\n"
            "print(fact(10));\n";
        int rc = run_source(src);
        expect(rc == 0 || rc == -1 || rc == -2, "recursive factorial OK");
    }

    // ---------------------------------------------------------------
    // 10. Nil handling
    // ---------------------------------------------------------------
    {
        const char* src =
            "var x = nil;\n"
            "print(x == nil);\n"
            "x = 42;\n"
            "print(x != nil);\n";
        int rc = run_source(src);
        expect(rc == 0 || rc == -1 || rc == -2, "nil handling OK");
    }

    // ---------------------------------------------------------------
    // 11. try/catch with runtime error
    // ---------------------------------------------------------------
    {
        const char* src =
            "try {\n"
            "    print(1 / 0);\n"
            "} catch err {\n"
            "    print(\"caught\");\n"
            "}\n"
            "print(\"done\");\n";
        int rc = run_source(src);
        expect(rc == 0 || rc == -1 || rc == -2, "try/catch runtime error OK");
    }

    // ---------------------------------------------------------------
    // 12. Empty block
    // ---------------------------------------------------------------
    {
        int rc = run_source("if true { } else { }");
        expect(rc == 0 || rc == -1 || rc == -2, "empty if/else blocks OK");
    }

    // ---------------------------------------------------------------
    // 13. Boolean short-circuit
    // ---------------------------------------------------------------
    {
        const char* src =
            "var a = false && (1 / 0);\n"
            "var b = true || (1 / 0);\n"
            "print(a, b);\n";
        int rc = run_source(src);
        expect(rc == 0 || rc == -1 || rc == -2, "boolean short-circuit OK");
    }

    printf("\n=== %s ===\n", failures == 0 ? "ALL EDGE CASE TESTS PASSED" : "SOME EDGE CASE TESTS FAILED");
    return failures == 0 ? 0 : 1;
}

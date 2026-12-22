// Fuzz test for the Spectra3D lexer — feeds random byte sequences to ensure
// no crashes (segfaults, infinite loops, out-of-bounds reads).
// Compiles with: gcc -std=c11 -O0 -Wall -Wextra -Iinclude -Isrc tests\test_fuzz.c src\mem.c src\lexer.c -o tests\test_fuzz.exe
#include "internal/lexer.h"
#include "internal/mem.h"

#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int failures = 0;

int main(void) {
    /* Suppress lexer error spam without closing stderr: writing to a closed
       stream is undefined behaviour and can hang the process. */
#if defined(_WIN32) || defined(__WIN32__) || defined(WIN32)
    freopen("nul", "w", stderr);
#else
    freopen("/dev/null", "w", stderr);
#endif

    printf("=== Lexer fuzz test ===\n\n");

    srand((unsigned)time(NULL));

    const int iterations = 50;
    const int max_len = 128;

    MemSystem mem;
    mem_system_init(&mem, NULL, 0);

    for (int i = 0; i < iterations; i++) {
        int len = rand() % max_len;
        char* src = (char*)mem_alloc(&mem, (size_t)len + 1);
        for (int j = 0; j < len; j++) {
            int r = rand() % 100;
            if (r < 70) src[j] = (char)(32 + rand() % 95);       // printable ASCII
            else if (r < 85) src[j] = (char)(rand() % 32);        // control chars
            else src[j] = (char)(0xC0 + rand() % 0x3F);           // UTF-8-ish lead
        }
        src[len] = '\0';

        Lexer lexer;
        lexer_init(&lexer, src, &mem);

        int tokens = 0;
        int max_tokens = 10000;
        int max_steps = 100000;
        int steps = 0;
        while (tokens < max_tokens && steps < max_steps) {
            Token tok = lexer_next(&lexer);
            tokens++;
            steps++;
            if (tok.type == TK_EOF) break;
        }

        if (steps >= max_steps) {
            printf("FAIL: iteration %d: lexer exceeded step limit (%d steps)\n", i, steps);
            failures++;
            break;
        }

        if (tokens >= max_tokens) {
            printf("FAIL: iteration %d: lexer did not terminate (%d tokens)\n", i, tokens);
            failures++;
            break;
        }

        mem_system_release_all(&mem);
    }

    mem_system_free(&mem);

    printf("Ran %d fuzz iterations.\n", iterations);
    printf("=== %s ===\n", failures == 0 ? "FUZZ TEST PASSED (no crashes)" : "FUZZ TEST FAILED");
    return failures == 0 ? 0 : 1;
}

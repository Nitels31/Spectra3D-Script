// OOM (out-of-memory) tests for the Spectra3D hybrid memory system (mem.c / mem.h).
// Uses mem_cap + longjmp to simulate OOM and verifies graceful recovery.
// Compiles with: gcc -std=c11 -O0 -Wall -Wextra -Iinclude -Isrc tests\test_oom.c src\mem.c -o tests\test_oom.exe
#include "internal/mem.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
static jmp_buf oom_jump;

static void expect(int cond, const char* msg) {
    if (!cond) {
        printf("FAIL: %s\n", msg);
        failures++;
    } else {
        printf("ok: %s\n", msg);
    }
}

int main(void) {
    printf("=== OOM tests for hybrid MemSystem ===\n\n");

    // ---------------------------------------------------------------
    // 1. Allocation under hard cap: longjmp on OOM
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 256);

        int r = setjmp(oom_jump);
        if (r == 0) {
            void* a = mem_alloc(&mem, 128);
            expect(a != NULL, "128-byte alloc under 256 cap OK");
            void* b = mem_alloc(&mem, 128);
            expect(b != NULL, "second 128-byte alloc under 256 cap OK");
            // third 128-byte alloc would exceed cap -> longjmp
            void* c = mem_alloc(&mem, 128);
            expect(c == NULL || mem_has_oom(&mem), "third alloc should trigger OOM");
        } else {
            expect(1, "recovered from OOM via longjmp");
        }
        expect(mem_has_oom(&mem), "has_oom flag set after OOM");
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 2. Recovery after OOM: small allocs still work after longjmp
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 64);

        int r = setjmp(oom_jump);
        if (r == 0) {
            void* a = mem_alloc(&mem, 64);
            expect(a != NULL, "64-byte alloc at cap OK");
            mem_alloc(&mem, 1); // should longjmp
        } else {
            // after longjmp, try a small alloc within remaining cap
            void* b = mem_alloc(&mem, 32);
            expect(b != NULL, "small alloc works after OOM recovery");
            mem_free(&mem, b);
        }
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 3. No cap (0): allocations never fail due to cap
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);

        void* a = mem_alloc(&mem, 1024 * 1024);
        expect(a != NULL, "1 MB alloc with no cap OK");
        expect(!mem_has_oom(&mem), "no OOM flag without cap");
        mem_free(&mem, a);
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 4. mem_strdup / mem_strndup under cap
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 32);

        int r = setjmp(oom_jump);
        if (r == 0) {
            char* s = mem_strdup(&mem, "hi");
            expect(s != NULL && strcmp(s, "hi") == 0, "strdup small string OK");
            char* t = mem_strndup(&mem, "hello world", 3);
            expect(t != NULL && memcmp(t, "hel", 3) == 0, "strndup OK");
            mem_alloc(&mem, 100); // force OOM
        } else {
            expect(1, "recovered from strdup OOM");
        }
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 5. bytes_allocated / bytes_freed tracking under cap
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 1024);

        void* a = mem_alloc(&mem, 100);
        size_t after_alloc = mem_bytes_allocated(&mem);
        expect(after_alloc > 0, "bytes_allocated grows after alloc");
        expect(mem_alloc_count(&mem) == 1, "alloc_count tracked");

        mem_free(&mem, a);
        expect(mem_bytes_freed(&mem) > 0, "bytes_freed tracked after free");
        expect(mem_free_count(&mem) == 1, "free_count tracked");

        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 6. release_all frees everything under cap
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 1024);

        void* a = mem_alloc(&mem, 50);
        (void)a;
        void* b = mem_alloc(&mem, 50);
        (void)b;
        expect(mem_bytes_allocated(&mem) > 0, "two allocs tracked (>0 bytes)");

        mem_system_release_all(&mem);
        expect(mem_bytes_allocated(&mem) == 0, "release_all resets live bytes");
        mem_system_free(&mem);
    }

    printf("\n=== %s ===\n", failures == 0 ? "ALL OOM TESTS PASSED" : "SOME OOM TESTS FAILED");
    return failures == 0 ? 0 : 1;
}

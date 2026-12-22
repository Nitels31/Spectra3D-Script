// Hard tests for the new hybrid memory system (mem.c / mem.h)
// Compiles with: gcc -std=c11 -O0 -Wall -Wextra -Iinclude -Isrc tests\test_mem_hard.c src\mem.c -o tests\test_mem_hard.exe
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
    // ------------------------------------------------------------------
    // 1. Basic alloc/free round trip
    // ------------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);

        void* p = mem_alloc(&mem, 64);
        expect(p != NULL, "alloc 64 bytes returns non-null");
        expect(mem_bytes_allocated(&mem) >= 64, "bytes_allocated tracked (>= requested due to header overhead)");

        void* q = mem_calloc(&mem, 4, 16);
        expect(q != NULL, "calloc returns non-null");
        char* z = (char*)q;
        int all_zero = 1;
        for (size_t i = 0; i < 4 * 16; i++) if (z[i] != 0) { all_zero = 0; break; }
        expect(all_zero, "calloc zero-initializes");

        void* r = mem_realloc(&mem, p, 256);
        expect(r != NULL, "realloc grows block");

        mem_free(&mem, r);
        mem_free(&mem, q);
        expect(mem_free_count(&mem) >= 2, "free_count incremented");
        mem_system_release_all(&mem);
        mem_system_free(&mem);
    }

    // ------------------------------------------------------------------
    // 2. Small block -> pool, large block -> OS
    // ------------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);

        void* small = mem_alloc_typed(&mem, MEM_TYPE_STRING, 32);
        expect(small != NULL, "alloc typed small block");

        void* large = mem_alloc_typed(&mem, MEM_TYPE_OBJECT, 4096);
        expect(large != NULL, "alloc typed large block");

        mem_free_typed(&mem, MEM_TYPE_STRING, small, 32);
        mem_free_typed(&mem, MEM_TYPE_OBJECT, large, 4096);
        mem_system_release_all(&mem);
        mem_system_free(&mem);
    }

    // ------------------------------------------------------------------
    // 3. Hard memory cap (OOM via longjmp)
    // ------------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 1024);

        int r = setjmp(oom_jump);
        if (r == 0) {
            void* p = mem_alloc(&mem, 512);
            expect(p != NULL, "first alloc under cap OK");
            void* q = mem_alloc(&mem, 512);
            expect(q != NULL, "second alloc under cap OK");
            // third alloc exceeds cap -> should longjmp
            void* bad = mem_alloc(&mem, 200);
            expect(bad == NULL, "should not reach here (OOM should longjmp)");
            printf("FAIL: expected longjmp on cap overflow\n");
            failures++;
        } else {
            expect(mem_has_oom(&mem), "has_oom flag set after longjmp");
        }
        mem_system_free(&mem);
    }

    // ------------------------------------------------------------------
    // 4. malloc failure path (simulate by tiny cap = 0)
    // ------------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, NULL, 0);
        // No error_jump: OOM calls abort(). We can't easily test abort without
        // a subprocess, but we can verify init/drain doesn't crash.
        void* p = mem_alloc(&mem, 16);
        expect(p != NULL, "alloc without error_jump works");
        mem_free(&mem, p);
        mem_system_release_all(&mem);
        mem_system_free(&mem);
    }

    // ------------------------------------------------------------------
    // 5. Telemetry counters
    // ------------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        mem_alloc_typed(&mem, MEM_TYPE_STRING, 100);
        mem_alloc_typed(&mem, MEM_TYPE_STRING, 200);
        mem_free_typed(&mem, MEM_TYPE_STRING, NULL, 0); // no-op
        expect(mem_alloc_count(&mem) >= 2, "alloc_count >= 2");
        expect(mem_bytes_allocated(&mem) >= 300, "bytes_allocated >= 300");
        mem_system_release_all(&mem);
        mem_system_free(&mem);
    }

    // ------------------------------------------------------------------
    // 6. mem_strndup / mem_strdup
    // ------------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        char* s1 = mem_strndup(&mem, "hello", 5);
        expect(s1 != NULL && strcmp(s1, "hello") == 0, "strndup copies content");
        char* s2 = mem_strdup(&mem, "world");
        expect(s2 != NULL && strcmp(s2, "world") == 0, "strdup copies content");
        mem_free(&mem, s1);
        mem_free(&mem, s2);
        mem_system_release_all(&mem);
        mem_system_free(&mem);
    }

    // ------------------------------------------------------------------
    // 7. Release-all then re-use (mass freeing pattern)
    // ------------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        void* a = mem_alloc(&mem, 100);
        void* b = mem_alloc(&mem, 200);
        (void)a; (void)b;
        mem_system_release_all(&mem);
        void* c = mem_alloc(&mem, 300);
        expect(c != NULL, "alloc after release_all works");
        mem_free(&mem, c);
        mem_system_free(&mem);
    }

    // ------------------------------------------------------------------
    // 8. Many allocations / frees (pool stress)
    // ------------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        void* ptrs[64];
        for (int i = 0; i < 64; i++) {
            ptrs[i] = mem_alloc(&mem, 16 + (i % 16));
            expect(ptrs[i] != NULL, "pool alloc stress");
        }
        for (int i = 0; i < 64; i++) mem_free(&mem, ptrs[i]);
        // re-allocate from pool
        for (int i = 0; i < 64; i++) {
            ptrs[i] = mem_alloc(&mem, 16 + (i % 16));
            expect(ptrs[i] != NULL, "pool re-alloc stress");
        }
        for (int i = 0; i < 64; i++) mem_free(&mem, ptrs[i]);
        mem_system_release_all(&mem);
        mem_system_free(&mem);
    }

    // ------------------------------------------------------------------
    // 9. Zero-size alloc
    // ------------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        void* z = mem_alloc(&mem, 0);
        expect(z != NULL, "zero-size alloc returns non-null");
        mem_free(&mem, z);
        mem_system_free(&mem);
    }

    if (failures == 0) {
        printf("\nALL MEMORY TESTS PASSED\n");
        return 0;
    }
    printf("\n%d test(s) FAILED\n", failures);
    return 1;
}

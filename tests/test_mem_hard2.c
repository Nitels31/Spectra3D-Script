// Жорсткі тести нової гібридної системи пам'яті (mem.c / mem.h)
// Компілювати: gcc -std=c11 -O0 -Wall -Wextra -Iinclude -Isrc tests\test_mem_hard2.c src\mem.c -o tests\test_mem_hard2.exe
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
    printf("=== Жорсткі тести системи пам'яті mem ===\n\n");

    // ---------------------------------------------------------------
    // 1. Базове алокування/звільнення в кількох інстансах MemSystem
    // ---------------------------------------------------------------
    {
        MemSystem m1, m2;
        mem_system_init(&m1, &oom_jump, 0);
        mem_system_init(&m2, &oom_jump, 0);

        void* a = mem_alloc(&m1, 128);
        void* b = mem_alloc(&m2, 256);
        expect(a != NULL && b != NULL, "дві незалежні ін스턴си MemSystem");

        // mem_alloc counts the block header and alignment, so it is >= the
        // requested size rather than exactly equal to it.
        size_t m1_bytes = mem_bytes_allocated(&m1);
        expect(m1_bytes >= 128, "m1 рахує власні байти");
        expect(mem_bytes_allocated(&m2) >= 256 && mem_bytes_allocated(&m2) > m1_bytes,
               "m2 рахує власні байти");

        mem_free(&m1, a);
        mem_free(&m2, b);
        mem_system_release_all(&m1);
        mem_system_release_all(&m2);
        mem_system_free(&m1);
        mem_system_free(&m2);
    }

    // ---------------------------------------------------------------
    // 2. ОМ через longjmp: відновлення після помилки
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 64);

        int r = setjmp(oom_jump);
        if (r == 0) {
            void* p = mem_alloc(&mem, 32);
            expect(p != NULL, "перший блок під лімітом ОК");
            void* q = mem_alloc(&mem, 32);
            expect(q != NULL, "другий блок під лімітом ОК");
            // третій перевищує ліміт (64 -> 96) => longjmp
            mem_alloc(&mem, 32);
            expect(0, "немає langenпу (повинен бути longjmp)");
        } else {
            expect(mem_has_oom(&mem), "прапор has_oom встановлено після OOM");
            // The two 32-byte blocks are still counted against mem_cap; without
            // releasing them the next allocation would longjmp back here forever.
            mem_system_release_all(&mem);
            // після longjmp система ще придатна до використання
            void* r2 = mem_alloc(&mem, 16);
            expect(r2 != NULL, "алокування працює після відновлення від OOM");
            mem_free(&mem, r2);
        }
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 3. Жорсткий ліміт пам'яті (mem_cap)
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 100);

        int r = setjmp(oom_jump);
        if (r == 0) {
            mem_alloc(&mem, 60);
            mem_alloc(&mem, 50); // 110 > 100 => OOM
            expect(0, "повинен бути longjmp при перевищенні ліміту");
        } else {
            expect(mem_has_oom(&mem), "has_oom після перевищення ліміту");
        }
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 4. Малий блок -> пул, великий блок -> ОС негайно
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);

        void* small = mem_alloc_typed(&mem, MEM_TYPE_STRING, 32);
        void* large = mem_alloc_typed(&mem, MEM_TYPE_OBJECT, 4096);
        expect(small != NULL && large != NULL, "малий і великий блоки алокуються");

        // телеметрія за типами
        expect(mem_alloc_count(&mem) == 2, "рахується кількість алокацій");

        mem_free_typed(&mem, MEM_TYPE_STRING, small, 32);
        mem_free_typed(&mem, MEM_TYPE_OBJECT, large, 4096);
        expect(mem_free_count(&mem) == 2, "звільнення рахуються");

        mem_system_release_all(&mem);
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 5. Стрес: багато малих алокацій (перевірка пулу)
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        void* ptrs[512];
        for (int i = 0; i < 512; i++) {
            ptrs[i] = mem_alloc(&mem, 8 + (i % 24));
            expect(ptrs[i] != NULL, "стрес: алокування малого блока");
        }
        for (int i = 0; i < 512; i++) mem_free(&mem, ptrs[i]);
        // повторне алокування з того ж пулу
        for (int i = 0; i < 512; i++) {
            ptrs[i] = mem_alloc(&mem, 8 + (i % 24));
            expect(ptrs[i] != NULL, "стрес: повторне алокування з пулу");
        }
        for (int i = 0; i < 512; i++) mem_free(&mem, ptrs[i]);
        mem_system_release_all(&mem);
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 6. Телеметрія: точність лічильників
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);

        void* p1 = mem_alloc_typed(&mem, MEM_TYPE_DICT, 64);
        void* p2 = mem_alloc_typed(&mem, MEM_TYPE_DICT, 64);
        void* p3 = mem_alloc_typed(&mem, MEM_TYPE_METHOD, 128);

        expect(mem_alloc_count(&mem) == 3, " alloc_count == 3");
        expect(mem_bytes_allocated(&mem) >= 256, "bytes_allocated >= 256 (з заголовками)");

        mem_free_typed(&mem, MEM_TYPE_DICT, p1, 64);
        expect(mem_free_count(&mem) == 1, "free_count == 1 після одного звільнення");

        mem_free(&mem, p2);
        mem_free(&mem, p3);
        expect(mem_free_count(&mem) == 3, "free_count == 3 після всіх звільнень");

        mem_system_release_all(&mem);
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 7. mem_strndup / mem_strdup
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        char* s1 = mem_strndup(&mem, "привіт", strlen("привіт"));
        char* s2 = mem_strdup(&mem, "світ");
        expect(s1 != NULL && strcmp(s1, "привіт") == 0, "strndup копіює вміст");
        expect(s2 != NULL && strcmp(s2, "світ") == 0, "strdup копіює вміст");
        mem_free(&mem, s1);
        mem_free(&mem, s2);
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 8. Нульовий розмір алокування
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        void* z = mem_alloc(&mem, 0);
        expect(z != NULL, "нульовий розмір повертає не-NULL");
        mem_free(&mem, z);
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 9. Повторне використання після release_all
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        void* x = mem_alloc(&mem, 1000);
        void* y = mem_alloc(&mem, 2000);
        mem_system_release_all(&mem);
        void* z = mem_alloc(&mem, 3000);
        expect(z != NULL, "алокування після release_all працює");
        mem_free(&mem, z);
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 10. mem_calloc обнулює пам'ять
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        void* c = mem_calloc(&mem, 10, 4);
        int ok = 1;
        unsigned char* p = (unsigned char*)c;
        for (int i = 0; i < 40; i++) if (p[i] != 0) { ok = 0; break; }
        expect(ok && c != NULL, "calloc обнулює пам'ять");
        mem_free(&mem, c);
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 11. realloc зберігає вміст при зростанні
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 0);
        char* s = (char*)mem_alloc(&mem, 8);
        memcpy(s, "abcdef", 6);
        char* s2 = (char*)mem_realloc(&mem, s, 64);
        expect(s2 != NULL && memcmp(s2, "abcdef", 6) == 0, "realloc зберігає вміст");
        mem_free(&mem, s2);
        mem_system_free(&mem);
    }

    // ---------------------------------------------------------------
    // 12. abstract: жодного exit(1) — лише longjmp або abort
    // ---------------------------------------------------------------
    {
        MemSystem mem;
        mem_system_init(&mem, &oom_jump, 10);
        int r = setjmp(oom_jump);
        if (r == 0) {
            mem_alloc(&mem, 100); // przekroczenie limitu -> longjmp
            expect(0, "повинен бути longjmp");
        } else {
            expect(mem_has_oom(&mem), "OOM обробляється через longjmp, а не exit(1)");
        }
        mem_system_free(&mem);
    }

    printf("\n");
    if (failures == 0) {
        printf("ВСІ ЖОРСТКІ ТЕСТИ ПРОЙДІЛИ\n");
        return 0;
    }
    printf("ПРОВАЛІЛОСЬ %d тестів\n", failures);
    return 1;
}

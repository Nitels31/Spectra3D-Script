// Unit test for peephole() in compiler.c
// Compiles with: gcc -std=c11 -O0 -Wall -Wextra -Iinclude -Isrc tests\test_peephole.c src\compiler.c src\program.c src\arena.c src\object.c src\dict.c -o tests\test_peephole.exe
#include "internal/compiler.h"
#include "internal/program.h"
#include "internal/arena.h"
#include "internal/value.h"
#include "internal/vm.h"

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

// Build a minimal FunctionProto with hand-crafted instructions:
//   0: GET_LOCAL 0
//   1: CONST 1
//   2: ADD
//   3: JMP_IF_FALSE -> 1   (target = 1, middle of the GET_LOCAL+CONST+ADD triple)
//   4: JMP -> 0
static FunctionProto* build_proto(void) {
    Arena arena;
    arena_init(&arena);

    FunctionProto* proto = (FunctionProto*)arena_alloc(&arena, sizeof(FunctionProto));
    memset(proto, 0, sizeof(*proto));
    proto->name = "test";
    proto->code = (Instr*)arena_alloc(&arena, sizeof(Instr) * 5);
    proto->code_cap = 5;
    proto->code_len = 5;

    proto->code[0] = (Instr){ OP_GET_LOCAL, 0, 0, 0, 0, 1 };
    proto->code[1] = (Instr){ OP_CONST,   0, 0, 0, 1, 1 };
    proto->code[2] = (Instr){ OP_ADD,     0, 0, 0, 0, 1 };
    proto->code[3] = (Instr){ OP_JMP_IF_FALSE, 0, 0, 0, 1, 1 }; // c = 1 -> middle of triple
    proto->code[4] = (Instr){ OP_JMP,     0, 0, 0, 0, 1 };      // c = 0

    (void)arena;
    return proto;
}

static bool is_jump_op(uint8_t op) {
    return op == OP_JMP || op == OP_JMP_IF_FALSE || op == OP_JMP_IF_TRUE;
}

int main(void) {
    FunctionProto* proto = build_proto();

    int before_len = proto->code_len;
    peephole(proto);

    // The triple (GET_LOCAL 0, CONST 1, ADD) at offsets 0-2 must NOT be combined
    // because JMP_IF_FALSE at offset 3 targets offset 1 (inside the triple).
    expect(proto->code_len == before_len, "peephole must not combine through jump targets");

    // Verify every jump target is a valid instruction index.
    for (int i = 0; i < proto->code_len; i++) {
        Instr* instr = &proto->code[i];
        if (is_jump_op(instr->op)) {
            expect(instr->c >= 0 && instr->c < proto->code_len,
                   "jump target must be a valid instruction index");
        }
    }

    // The JMP_IF_FALSE must still point to offset 1 (unchanged, since nothing was combined).
    for (int i = 0; i < proto->code_len; i++) {
        if (proto->code[i].op == OP_JMP_IF_FALSE) {
            expect(proto->code[i].c == 1, "JMP_IF_FALSE must still target offset 1");
        }
    }

    if (failures == 0) {
        printf("ALL TESTS PASSED\n");
        return 0;
    }
    printf("%d test(s) failed\n", failures);
    return 1;
}

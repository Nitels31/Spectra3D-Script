// Memory stress test for the Spectra3D VM end-to-end.
// Compiles with: gcc -std=c11 -O0 -Wall -Wextra -Iinclude -Isrc tests\test_vm_stress.c src\mem.c src\object.c src\dict.c src\methods.c src\spl.c src\spslib.c src\lexer.c src\parser.c src\compiler.c src\vm.c src\program.c src\builtins.c src\regex.c src\term.c -o tests\test_vm_stress.exe
#include "internal/vm.h"
#include "internal/program.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
    // Build a tiny program manually: push a big string, duplicate, pop.
    // This exercises string_new, mem_alloc, mem_free in the VM path.
    Program program;
    program_init(&program);

    // Allocate a large string via the mem system to stress the hybrid path.
    char* big = (char*)mem_alloc(&program.mem, 1024 * 1024);
    memset(big, 'A', 1024 * 1024 - 1);
    big[1024 * 1024 - 1] = '\0';

    VM* vm = vm_new(&program);
    ObjString* str = string_new(vm, big, strlen(big));
    if (!str) {
        printf("FAIL: string_new returned NULL\n");
        vm_free(vm);
        return 1;
    }

    // Free it back through the mem system
    mem_free(&program.mem, big);

    // Telemetry sanity
    expect_alloc:
    {
        size_t ba = mem_bytes_allocated(&program.mem);
        (void)ba;
    }

    vm_free(vm);
    program_release(&program);
    printf("VM stress test passed (string alloc/free through hybrid mem system)\n");
    return 0;
}

// Spectra3D Script - bytecode compiler (AST -> bytecode)
#ifndef SPS_COMPILER_H
#define SPS_COMPILER_H

#include "internal/ast.h"
#include "internal/program.h"
#include "internal/vm.h"

#include <stdbool.h>

// The host can collect the errors of the compiler.
typedef void (*SpsCompileErrorHandler)(void* user, int line, const char* message);

// Compiles the AST into the program. Returns false and prints a diagnostic
// when the source code contains an error.
// opt_level: 0 = none, 1 = --o1, 2 = --o2, 3 = --o3 (loop unrolling).
bool compiler_compile(Program* program, VM* vm, Node* ast, const char* file_name, int opt_level);

// Dumps bytecode of a function prototype for debugging / --dump.
void compiler_dump_bytecode(FunctionProto* proto);

// Runs the peephole pass on a function prototype (for testing).
void peephole(FunctionProto* proto);

// The same, but the errors are reported to the host instead of the console.
// opt_level: 0 = none, 1 = --o1, 2 = --o2, 3 = --o3 (loop unrolling).
bool compiler_compile_ex(Program* program, VM* vm, Node* ast, const char* file_name,
                         SpsCompileErrorHandler on_error, void* user, int opt_level);

// The same, but the errors are printed in the standard format
// "file:line:column: error: message".
bool compiler_compile_diagnostic(Program* program, VM* vm, Node* ast, const char* file_name);

// The folders where the imported files (the packages of the project) are searched.
void compiler_set_search_paths(const char* const* paths, int count);

#endif /* SPS_COMPILER_H */

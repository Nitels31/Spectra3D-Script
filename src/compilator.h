// Spectra3D Script - standalone compiler (compilator)
// Generates a TRUE standalone PE32+ .exe with no external dependencies.
// Reads .sps, compiles to bytecode, generates x86-64 machine code VM,
// embeds bytecode in .data section, writes .exe directly (no gcc, no linker).
#ifndef SPS_COMPILATOR_H
#define SPS_COMPILATOR_H

#include <stdbool.h>

int compilator_main(int argc, char** argv);

#endif /* SPS_COMPILATOR_H */

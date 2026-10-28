// Spectra3D Script - standalone compiler (compilator)
// Generates a standalone PE32+ .exe: compiles .sps to bytecode, embeds it
// in a Windows executable with an x86-64 VM interpreter in machine code.
// No gcc, no DLLs, no runtime dependencies at execution time.
#ifndef SPS_COMPILATOR_H
#define SPS_COMPILATOR_H

#include <stdbool.h>

int compilator_main(int argc, char** argv);

#endif /* SPS_COMPILATOR_H */

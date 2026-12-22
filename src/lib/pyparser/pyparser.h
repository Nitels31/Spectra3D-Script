// Spectra3D Script - Python executor (pure C, no Python API)
// Calls the system python interpreter to execute scripts.

#ifndef SPS_PYPARSER_H
#define SPS_PYPARSER_H

#include "internal/vm.h"

void sps_pyparse_init(VM* vm);
Value sps_pyparse_get(VM* vm, int argc, Value* args, void* user);

#endif

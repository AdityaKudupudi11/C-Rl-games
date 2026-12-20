// sim_dll.c - single translation unit for the shared library. No Windows or
// rendering code is pulled in, so this builds on Windows, Linux and macOS.
//
//   Windows (MSVC):  build_dll.bat   -> build\snake_sim.dll
//   Linux/macOS:     build_dll.sh    -> build/libsnake_sim.so
#ifndef SIM_DLL
#define SIM_DLL
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#include "utils.c"
#include "math.c"
#include "collision.c"
#include "sim.c"

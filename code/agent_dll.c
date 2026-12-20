// agent_dll.c - exposes agent.c as a shared library so a .snk file can be checked from Python
// (training/test_agent_c.py) before it goes into the game. Not used by the game itself.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "utils.c"
#include "sim.h"
#include "agent.c"

#if defined(_WIN32)
  #define SHIM_API __declspec(dllexport)
#else
  #define SHIM_API __attribute__((visibility("default")))
#endif

SHIM_API void *agent_shim_create(void)                { return calloc(1, sizeof(Agent)); }
SHIM_API void  agent_shim_destroy(void *a)            { agent_free((Agent *)a); free(a); }
SHIM_API int   agent_shim_load(void *a, const char *path, char *err, int n) { return agent_load((Agent *)a, path, err, n); }
SHIM_API int   agent_shim_act(void *a, const float *obs, float *q) { return agent_act((const Agent *)a, obs, q); }
SHIM_API int   agent_shim_ticks(void *a)              { return (int)((Agent *)a)->ticks; }
SHIM_API int   agent_shim_walls(void *a)              { return (int)((Agent *)a)->walls_kill; }

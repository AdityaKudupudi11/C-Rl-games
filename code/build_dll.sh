#!/usr/bin/env sh
# Builds the simulation as a shared library for Python / training (Linux, macOS, Kaggle, Colab).
# Output: ../build/libsnake_sim.so
set -e
cd "$(dirname "$0")"
mkdir -p ../build
gcc -O2 -shared -fPIC -fvisibility=hidden -DSIM_DLL -Wall -Wextra -Wno-unused-function -Wno-unused-variable \
    -o ../build/libsnake_sim.so sim_dll.c -lm
echo "built ../build/libsnake_sim.so"

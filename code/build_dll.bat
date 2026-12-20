@echo off
:: Builds the simulation as a DLL for Python / training.  Output: ..\build\snake_sim.dll
:: Run from a Developer Command Prompt (cl must be on the PATH).
if not exist ..\build mkdir ..\build
pushd ..\build

cl -nologo -O2 -W4 -wd4100 -wd4505 -wd4201 -DSIM_DLL -LD ..\code\sim_dll.c /Fe:snake_sim.dll

del sim_dll.obj snake_sim.lib snake_sim.exp > NUL 2> NUL
popd

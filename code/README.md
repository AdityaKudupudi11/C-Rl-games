# Snake (Win32 software renderer)

A new Snake game written in plain C for Windows. There is no game engine and no GPU API: everything is drawn into a 32-bit pixel buffer on the CPU and copied to the window with GDI.

## Controls

| Key | Action |
|---|---|
| Arrow keys / WASD | Turn the snake |
| Tab | Switch between human and AI control (needs an agent file, see below) |
| Esc | Quit |

## Gameplay

- The snake moves continuously and turns in 90° steps. It can never reverse into itself.
- Eat the pulsing food to grow by one segment, score points (your current tail length), and speed up slightly.
- Hitting your own tail cuts it off at the segment you hit and costs one life. You start with 3 lives.
- At 0 lives, "GAME OVER" is shown for 1.5 seconds and a new round begins. The high score is kept for the session.
- By default the arena **wraps around**: leaving one side brings you back on the opposite side. Set `SIM_DEFAULT_WALLS_KILL 1` in `sim.h` to make walls end the round instead.

## Build and run

Requirements: Windows and the MSVC compiler (`cl`). Run from a **Developer Command Prompt for Visual Studio** so `cl` is on the PATH.

```bat
run.bat
```

This runs `code\build.bat` and then launches `build\win32_platform.exe`. The build is a single translation unit: `win32_platform.c` includes all the other `.c` files.

## Project layout

```
run.bat                 build + run
code/
  win32_platform.c      entry point, window, input, main loop (fixed 60 Hz step)
  sim.h / sim.c         simulation core: all game rules, no drawing, no globals (struct Sim)
  sim_dll.c             builds sim.c as a shared library (snake_sim.dll / libsnake_sim.so)
  game.c                game layer: keyboard / AI -> sim, game-over banner, drawing (render_game)
  agent.c               loads a .snk agent file and runs its network (plain C, no libraries)
  agent_dll.c           agent.c as a shared library, only used by training/test_agent_c.py
  software_rendering.c  pixel buffer: clear, rect, circle, world->screen transform
  console.c             5x5 block font for text and numbers
  collision.c           AABB overlap test
  math.c                RNG (xorshift32), clamp, v2 helpers
  platform_common.c     Input / Button types
  utils.c               typedefs (u32, f32, v2 ...) and macros
  build.bat             MSVC build script for the game
  build_dll.bat/.sh     build script for the simulation library
tests/
  test_sim_dll.py       Python (ctypes) tests for the simulation library
training/
  snake_env.py          Python environment around the simulation library, rewards, evaluation
  train_dqn.py          Double DQN training (PyTorch), checkpoints, export
  agent_file.py         the .snk agent file format (writer, reader, converter)
  snake_dqn_kaggle.ipynb  notebook that builds the library, tests, trains and exports on Kaggle
  test_env.py, test_agent_c.py   tests for the environment and for the agent code
```

## AI agent

A trained agent can play the game. It is a small neural network stored in a `.snk` file and run in plain C (`code/agent.c`), so no extra libraries are needed.

- Put the file next to the exe as `build\agent.snk` (the game also checks the folder it was started from), or start the game with a file: `build\win32_platform.exe path\to\other.snk`.
- Press **Tab** to hand control to the agent and back. The top right of the screen shows `HUMAN` or `AI`, and `NO AGENT` if no file was loaded.
- The agent decides every N simulation ticks (6 for the supplied agent), using the same observation function it was trained with (`sim_get_obs`). The tick rate and the wall mode it was trained in are stored in the file; if the wall mode differs from the game, the game switches to it and starts a new round.
- If the agent goes 300 decisions without eating (it is circling), it takes a short burst of random turns to break out.
- A bad or incompatible file is rejected with a message box instead of crashing.

To use another agent: train it (`training/snake_dqn_kaggle.ipynb`), export the `.snk` file, and give it to the game. `python training/test_agent_c.py my_agent.snk` checks that file against the reference before you play it.

## Simulation library (for Python / experiments)

The rules live in `sim.c` and know nothing about windows or drawing, so the same code also builds as a shared library that Python can drive:

```bat
code\build_dll.bat          :: Windows  -> build\snake_sim.dll
sh code/build_dll.sh        # Linux/macOS -> build/libsnake_sim.so
python tests/test_sim_dll.py
```

Each game is a separate `Sim` object (create / reset(seed) / step(action, ticks) / get_obs / get_info / destroy), so many games can run side by side and the same seed always gives the same game. The full API and the observation layout are documented in `sim.h`.

## How it works

**Main loop.** Window messages are read, then the simulation runs in fixed 1/60 s steps with an accumulator, so game speed does not depend on frame rate. The frame is rendered once per loop pass and copied to the window with `StretchDIBits`.

**Coordinates.** The game works in "world units". The arena is 170 x 80 units (half size 85 x 40) centred on (0,0) with +y up. `draw()` converts world units to pixels and keeps a 1.77 aspect ratio.

**Tail.** The head leaves a breadcrumb in a ring buffer (`path_history`) every 1.5 units along its path. Tail segment `i` is placed on the i-th most recent breadcrumb, so the tail follows every turn exactly and its spacing is independent of frame rate. Eating adds a segment, and a self-hit cuts the tail at that segment.

**Turning.** Key presses are queued (up to 3). Only 90° turns relative to the last queued direction are accepted. A queued turn is applied only after the head has travelled at least 3.5 units since the previous turn, so two quick taps can never fold the snake back onto its own tail.

**Food placement.** The arena is divided into a 20 x 10 grid of regions. Food spawns in a random region that the snake is not occupying.

## Configuration (`sim.h`)

| Macro | Default | Meaning |
|---|---|---|
| `SIM_DEFAULT_WALLS_KILL` | 0 | 0 = wrap around, 1 = walls end the round (also switchable at runtime) |
| `SIM_START_TAIL` | 7 | Starting number of tail segments |
| `SIM_START_LIVES` | 3 | Lives per round |
| `SIM_BASE_SPEED` / `SIM_MAX_SPEED` | 30 / 90 | Head speed range (units per second) |
| `SIM_SEGMENT_DIST` | 1.5 | Distance between tail segments |
| `SIM_SAFE_SEGMENTS` | 5 | First N segments can never hit the head |
| `SIM_MIN_TURN_DIST` | 3.5 | Minimum travel between two applied turns |
| `GAME_OVER_TIME` (`game.c`) | 1.5 | Seconds the game-over banner shows |

## Roadmap

- [ ] Save the high score to a file
- [ ] Background music
- [ ] Particle effects on collisions
- [ ] Power-ups and new levels

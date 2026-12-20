"""Smoke / regression tests for the simulation shared library, driven through ctypes
exactly the way a training script would drive it.

    sh code/build_dll.sh          (Linux/macOS)   or   code\\build_dll.bat   (Windows)
    python tests/test_sim_dll.py [path/to/library]
"""
import ctypes as C
import math
import os
import sys
import time

here = os.path.dirname(os.path.abspath(__file__))
build = os.path.join(here, "..", "build")
if len(sys.argv) > 1:
    path = sys.argv[1]
else:
    path = next(p for p in (os.path.join(build, n) for n in
                            ("snake_sim.dll", "libsnake_sim.so", "libsnake_sim.dylib"))
                if os.path.exists(p))
lib = C.CDLL(os.path.abspath(path))

f32p = C.POINTER(C.c_float)
lib.sim_create.argtypes = [C.c_uint32];          lib.sim_create.restype = C.c_void_p
lib.sim_destroy.argtypes = [C.c_void_p]
lib.sim_reset.argtypes = [C.c_void_p, C.c_uint32]
lib.sim_step.argtypes = [C.c_void_p, C.c_int, C.c_int];  lib.sim_step.restype = C.c_int
lib.sim_is_done.argtypes = [C.c_void_p];         lib.sim_is_done.restype = C.c_int
lib.sim_get_obs.argtypes = [C.c_void_p, f32p]
lib.sim_get_info.argtypes = [C.c_void_p, f32p]
lib.sim_set_walls_kill.argtypes = [C.c_void_p, C.c_int]
for name in ("sim_version", "sim_obs_size", "sim_info_size", "sim_num_actions"):
    getattr(lib, name).restype = C.c_int
lib.sim_dt.restype = C.c_float

OBS, INFO, NACT = lib.sim_obs_size(), lib.sim_info_size(), lib.sim_num_actions()
UP, DOWN, LEFT, RIGHT = 0, 1, 2, 3
EV_ATE, EV_HIT, EV_DIED = 1, 2, 4


class Env:
    def __init__(self, seed=1, walls_kill=0):
        self.h = lib.sim_create(seed)
        lib.sim_set_walls_kill(self.h, walls_kill)
        lib.sim_reset(self.h, seed)
        self._o = (C.c_float * OBS)()
        self._i = (C.c_float * INFO)()

    def reset(self, seed):
        lib.sim_reset(self.h, seed)

    def step(self, action, ticks=6):
        return lib.sim_step(self.h, action, ticks)

    def obs(self):
        lib.sim_get_obs(self.h, self._o)
        return list(self._o)

    def info(self):
        lib.sim_get_info(self.h, self._i)
        return list(self._i)

    def done(self):
        return bool(lib.sim_is_done(self.h))

    def close(self):
        lib.sim_destroy(self.h)


def check(name, ok, detail=""):
    print(("PASS  " if ok else "FAIL  ") + name + (("  " + detail) if detail else ""))
    if not ok:
        check.failed += 1
check.failed = 0


# 1 -- ABI ---------------------------------------------------------------
check("ABI constants", (lib.sim_version(), OBS, INFO, NACT) == (1, 18, 11, 4),
      f"version={lib.sim_version()} obs={OBS} info={INFO} actions={NACT} dt={lib.sim_dt():.5f}")

# 2 -- determinism: same seed + same actions => identical trajectories ----
import random
a, b = Env(42), Env(42)
rng = random.Random(0)
same = True
for t in range(20000):
    act = rng.choice([-1, 0, 1, 2, 3])
    a.step(act); b.step(act)
    if a.obs() != b.obs() or a.info() != b.info():
        same = False
        break
    if a.done():
        a.reset(t); b.reset(t)
check("two instances, same seed, same actions stay identical", same)

# 3 -- independence: stepping one instance must not touch another ---------
c, d = Env(7), Env(7)
before = d.obs()
for _ in range(500):
    c.step(rng.choice([0, 1, 2, 3]))
check("instances are independent (no shared state)", d.obs() == before)

# 4 -- reset(seed) reproduces the first observation -----------------------
c.reset(7)
check("reset(seed) restores the initial state", c.obs() == before)

# 5 -- observation / info invariants over a long random run ---------------
e = Env(5)
ok = True
for t in range(60000):
    e.step(rng.choice([-1, 0, 1, 2, 3]), rng.choice([1, 3, 6]))
    o, i = e.obs(), e.info()
    if not all(math.isfinite(x) for x in o + i) or max(abs(x) for x in o) > 1.0001:
        ok = False
        break
    if abs(i[5]) > 83.6 or abs(i[6]) > 38.6 or not (5 <= i[2] <= 1024):
        ok = False
        break
    if e.done():
        e.reset(t)
check("obs finite and in [-1,1]; head inside arena; tail length sane", ok)

# 6 -- wall modes ----------------------------------------------------------
w = Env(3, walls_kill=0); died = 0
for _ in range(2000):
    w.step(RIGHT, 6); died |= w.done()
check("wrap mode: driving into the wall never ends the round", not died)
k = Env(3, walls_kill=1); ev = 0
for _ in range(2000):
    ev |= k.step(RIGHT, 6)
    if k.done():
        break
check("walls_kill mode: driving into the wall ends the round", k.done() and (ev & EV_DIED) != 0)

# 7 -- the fast-turn bug: UP then LEFT on consecutive ticks must not hurt --
f = Env(9)
f.step(UP, 1); f.step(LEFT, 1)
for _ in range(200):
    f.step(-1, 1)
check("UP,LEFT on consecutive ticks does not kill / cost a life", f.info()[1] == 3 and f.info()[2] == 7)

# 8 -- a trivial chaser using only the observation can eat food -----------
# obs[0], obs[1] = food offset (x, y). If the sign conventions were wrong this fails.
g = Env(11); ate = 0
for t in range(4000):
    o = g.obs()
    if abs(o[0]) > abs(o[1]):
        act = RIGHT if o[0] > 0 else LEFT
    else:
        act = UP if o[1] > 0 else DOWN
    ate += bool(g.step(act, 6) & EV_ATE)
    if g.done():
        g.reset(t)
check("greedy chaser eats food using obs[0:2] (sign conventions correct)", ate >= 15, f"ate={ate}")

# 9 -- throughput ----------------------------------------------------------
h = Env(1); t0 = time.time(); n = 0
while time.time() - t0 < 1.0:
    h.step(rng.choice([0, 1, 2, 3]), 6); h.obs(); n += 1
    if h.done():
        h.reset(n)
print(f"INFO  throughput: ~{n:,} decision steps/sec (6 ticks each, incl. obs read) on one core")

print("\nALL PASSED" if not check.failed else f"\n{check.failed} FAILED")
sys.exit(1 if check.failed else 0)

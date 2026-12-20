"""Builds a trace from the C library, then runs test_core.js against it. Needs node and the built library."""
import ctypes as C, json, os, subprocess, sys, tempfile
import numpy as np
here = os.path.dirname(os.path.abspath(__file__)); root = os.path.join(here, "..")
sys.path.insert(0, os.path.join(root, "training"))
import agent_file as af
from snake_env import load_library

lib = load_library(os.path.join(root, "build", "libsnake_sim.so"))
rng = np.random.default_rng(7); ops = []
obs = np.zeros(18, np.float32); inf = np.zeros(11, np.float32)
for walls in (0, 1):
    h = lib.sim_create(1); lib.sim_set_walls_kill(h, walls); seed = 100 * (walls + 1)
    lib.sim_reset(h, seed); ops.append(dict(op="reset", seed=seed, walls=walls))
    for _ in range(4000):
        a, t = int(rng.choice([-1, 0, 1, 2, 3])), int(rng.choice([1, 3, 6]))
        ev = lib.sim_step(h, a, t); lib.sim_get_obs(h, obs.ctypes.data); lib.sim_get_info(h, inf.ctypes.data)
        ops.append(dict(op="step", a=a, t=t, ev=ev, obs=obs.tolist(), info=inf.tolist()))
        if lib.sim_is_done(h):
            seed += 1; lib.sim_reset(h, seed); ops.append(dict(op="reset", seed=seed, walls=walls))
    lib.sim_destroy(h)
snk = os.path.join(root, "agents", "demo_agent.snk")
layers = af.read_agent(snk)["layers"]; xs = rng.uniform(-1, 1, (500, 18)).astype(np.float32)
d = tempfile.mkdtemp(); tr, rf = os.path.join(d, "trace.json"), os.path.join(d, "ref.json")
json.dump(ops, open(tr, "w")); json.dump(dict(obs=xs.tolist(), q=af.forward(layers, xs).tolist()), open(rf, "w"))
sys.exit(subprocess.run(["node", os.path.join(here, "test_core.js"), tr, snk, rf]).returncode)

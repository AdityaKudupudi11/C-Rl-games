"""
Checks the game's C agent code (code/agent.c) against the numpy reference, and checks that bad
agent files are rejected with a clear message instead of crashing the game.

    python test_agent_c.py                    # self-test with random networks
    python test_agent_c.py my_agent.snk       # ALSO check a real agent file before putting it in the game

Needs gcc (Linux, macOS, WSL or Kaggle). The game itself is built with MSVC as usual.
"""
import ctypes as C
import os
import struct
import subprocess
import sys
import tempfile

import numpy as np

import agent_file as af

here = os.path.dirname(os.path.abspath(__file__))
code_dir = next(d for d in (os.path.join(here, "..", "code"), here) if os.path.exists(os.path.join(d, "agent_dll.c")))
tmp = tempfile.mkdtemp()
so = os.path.join(tmp, "libagent_shim.so")
subprocess.run(["gcc", "-O2", "-shared", "-fPIC", "-fvisibility=hidden", "-Wall", "-Wno-unused-function",
                "-Wno-unused-variable", "-o", so, os.path.join(code_dir, "agent_dll.c"), "-lm"],
               check=True, cwd=code_dir)
lib = C.CDLL(so)
vp = C.c_void_p
lib.agent_shim_create.restype = vp
lib.agent_shim_destroy.argtypes = [vp]
lib.agent_shim_load.argtypes = [vp, C.c_char_p, C.c_char_p, C.c_int]
lib.agent_shim_act.argtypes = [vp, vp, vp]
lib.agent_shim_ticks.argtypes = [vp]
lib.agent_shim_walls.argtypes = [vp]

failed = 0


def check(name, ok, detail=""):
    global failed
    print(("PASS  " if ok else "FAIL  ") + name + (("  " + detail) if detail else ""))
    failed += (not ok)


def c_load(path):
    h = lib.agent_shim_create()
    err = C.create_string_buffer(400)
    rc = lib.agent_shim_load(h, path.encode(), err, 400)
    return h, rc, err.value.decode()


def compare(path, n=3000, seed=0):
    """C forward pass vs numpy on n random observations. Returns (max q error, action mismatches)."""
    a = af.read_agent(path)
    h, rc, err = c_load(path)
    assert rc == 0, err
    rng = np.random.default_rng(seed)
    obs = rng.uniform(-1, 1, (n, af.OBS_DIM)).astype(np.float32)
    ref = af.forward(a["layers"], obs)
    worst, bad = 0.0, 0
    q = np.zeros(af.N_ACTIONS, np.float32)
    for i in range(n):
        act = lib.agent_shim_act(h, obs[i].ctypes.data, q.ctypes.data)
        worst = max(worst, float(np.abs(q - ref[i]).max()))
        top2 = np.sort(ref[i])[-2:]
        if act != int(ref[i].argmax()) and top2[1] - top2[0] > 1e-4:     # ignore genuine near-ties
            bad += 1
    ticks, walls = lib.agent_shim_ticks(h), lib.agent_shim_walls(h)
    lib.agent_shim_destroy(h)
    return worst, bad, ticks, walls


rng = np.random.default_rng(1)


def random_net(sizes):
    return [(rng.standard_normal((o, i)).astype(np.float32) * 0.3, rng.standard_normal(o).astype(np.float32) * 0.1)
            for i, o in zip(sizes[:-1], sizes[1:])]


# 1 -- the C forward pass equals numpy, for several architectures --------------------------
for sizes in ([18, 128, 128, 4], [18, 64, 4], [18, 256, 128, 64, 4], [18, 4]):
    p = os.path.join(tmp, f"net_{'_'.join(map(str, sizes))}.snk")
    af.write_agent(p, random_net(sizes), ticks=6, walls_kill=0)
    worst, bad, ticks, walls = compare(p)
    check(f"C matches numpy for network {sizes}", worst < 1e-4 and bad == 0 and ticks == 6 and walls == 0,
          f"max Q error {worst:.2e}, action mismatches {bad}")

# 1b -- PyTorch-style state_dict keys are turned into layers in the right order
sd = {}
net = random_net([18, 32, 16, 4])
for pos, (W, b) in zip((0, 2, 4), net):               # nn.Sequential(Linear, ReLU, Linear, ReLU, Linear)
    sd[f"{pos}.weight"], sd[f"{pos}.bias"] = W, b
got = af.layers_from_state_dict(sd)
check("state_dict -> layers keeps order and shapes",
      len(got) == 3 and all((g[0] == n[0]).all() and (g[1] == n[1]).all() for g, n in zip(got, net)))

# 2 -- metadata survives: ticks and wall mode ----------------------------------------------
p = os.path.join(tmp, "meta.snk")
af.write_agent(p, random_net([18, 32, 4]), ticks=9, walls_kill=1)
_, _, ticks, walls = compare(p, n=10)
check("ticks-per-decision and wall mode are read from the file", (ticks, walls) == (9, 1), f"ticks={ticks} walls={walls}")

# 3 -- bad files are rejected with a message (never a crash) --------------------------------
good = os.path.join(tmp, "good.snk")
af.write_agent(good, random_net([18, 32, 4]), ticks=6, walls_kill=0)
raw = open(good, "rb").read()


def variant(name, data):
    p = os.path.join(tmp, name)
    open(p, "wb").write(data)
    return p


def patched_header(index, value):          # header word index: 0 fmt, 1 sim, 2 obs, 3 actions, 4 ticks, 5 walls, 6 layers
    b = bytearray(raw)
    struct.pack_into("<I", b, 4 + 4 * index, value)
    return bytes(b)


nan_file = bytearray(raw)
struct.pack_into("<f", nan_file, len(raw) - 8, float("nan"))
cases = [
    ("missing file", None, 1, "Cannot open"),
    ("bad magic", b"XXXX" + raw[4:], 2, "not a snake agent"),
    ("truncated weights", raw[:-40], 2, "truncated"),
    ("truncated header", raw[:20], 2, "truncated"),
    ("extra bytes at the end", raw + b"\0\0\0\0", 2, "extra data"),
    ("wrong observation size", patched_header(2, 20), 2, "observation"),
    ("wrong simulation version", patched_header(1, 99), 2, "simulation version"),
    ("wrong number of actions", patched_header(3, 5), 2, "actions"),
    ("invalid ticks", patched_header(4, 0), 2, "ticks"),
    ("invalid wall mode", patched_header(5, 7), 2, "wall mode"),
    ("NaN in weights", bytes(nan_file), 2, "invalid number"),
]
for name, data, want_rc, want_text in cases:
    path = os.path.join(tmp, "does_not_exist.snk") if data is None else variant("bad.snk", data)
    h, rc, err = c_load(path)
    check(f"rejects: {name}", rc == want_rc and want_text in err, f"rc={rc} message={err.splitlines()[0] if err else ''!r}")
    lib.agent_shim_destroy(h)

# 4 -- optional: check a real agent file ----------------------------------------------------
if len(sys.argv) > 1:
    real = sys.argv[1]
    print("\n" + af.describe(real))
    worst, bad, ticks, walls = compare(real)
    check(f"C matches numpy for {os.path.basename(real)}", worst < 1e-4 and bad == 0,
          f"max Q error {worst:.2e}, action mismatches {bad}")

print("\nALL PASSED" if not failed else f"\n{failed} FAILED")
sys.exit(1 if failed else 0)

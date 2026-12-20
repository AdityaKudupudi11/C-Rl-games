"""
agent_file.py - the .snk agent file: a trained network in a format the game loads directly.

Why not ONNX Runtime? The agent is a tiny MLP (a few matrix multiplications), so the game just
runs it in plain C (code/agent.c): no DLL, no headers, no version matching. To use another
agent, train it, convert it to a .snk file, and pass that file to the game.

File layout (all little-endian):
    4 bytes   magic 'SNKA'
    7 x u32   format_version, sim_version, obs_dim, n_actions, ticks_per_decision, walls_kill, n_layers
    n_layers x (u32 in_dim, u32 out_dim)
    for each layer: float32 W[out_dim][in_dim] (row-major, exactly like a PyTorch Linear.weight),
                    float32 b[out_dim]
Network: ReLU after every layer except the last. The last layer outputs one Q-value per action.

Needs only numpy (torch is imported lazily, only by convert_checkpoint).

    python agent_file.py convert best.pt agent.snk [--ticks 6] [--walls-kill 0]
    python agent_file.py info agent.snk
"""
import argparse
import struct

import numpy as np

MAGIC = b"SNKA"
FORMAT_VERSION = 1
SIM_VERSION = 1            # must equal SIM_VERSION in sim.h
OBS_DIM = 18               # must equal SIM_OBS_SIZE in sim.h
N_ACTIONS = 4              # must equal SIM_NUM_ACTIONS in sim.h


def write_agent(path, layers, ticks=6, walls_kill=0, sim_version=SIM_VERSION):
    """layers: list of (W[out, in], b[out]). ticks/walls_kill must match how the agent was trained."""
    layers = [(np.ascontiguousarray(W, np.float32), np.ascontiguousarray(b, np.float32)) for W, b in layers]
    for k, (W, b) in enumerate(layers):
        assert W.ndim == 2 and b.shape == (W.shape[0],), f"layer {k}: bad shapes {W.shape} {b.shape}"
        if k:
            assert W.shape[1] == layers[k - 1][0].shape[0], f"layer {k}: input size does not match previous output"
    assert layers[0][0].shape[1] == OBS_DIM, f"first layer takes {layers[0][0].shape[1]} inputs, game observation has {OBS_DIM}"
    assert layers[-1][0].shape[0] == N_ACTIONS, f"last layer has {layers[-1][0].shape[0]} outputs, game has {N_ACTIONS} actions"
    with open(path, "wb") as f:
        f.write(MAGIC)
        f.write(struct.pack("<7I", FORMAT_VERSION, sim_version, OBS_DIM, N_ACTIONS, int(ticks), int(walls_kill), len(layers)))
        for W, _ in layers:
            f.write(struct.pack("<2I", W.shape[1], W.shape[0]))
        for W, b in layers:
            f.write(W.astype("<f4").tobytes())
            f.write(b.astype("<f4").tobytes())


def read_agent(path):
    data = open(path, "rb").read()
    if data[:4] != MAGIC:
        raise ValueError("not a snake agent file (bad magic)")
    fv, sv, obs, nact, ticks, walls, nl = struct.unpack_from("<7I", data, 4)
    off = 4 + 28
    dims = [struct.unpack_from("<2I", data, off + 8 * k) for k in range(nl)]
    off += 8 * nl
    layers = []
    for din, dout in dims:
        W = np.frombuffer(data, "<f4", dout * din, off).reshape(dout, din).copy(); off += 4 * dout * din
        b = np.frombuffer(data, "<f4", dout, off).copy(); off += 4 * dout
        layers.append((W, b))
    if off != len(data):
        raise ValueError(f"file size mismatch: parsed {off} bytes, file has {len(data)}")
    return dict(format_version=fv, sim_version=sv, obs_dim=obs, n_actions=nact, ticks=ticks,
                walls_kill=walls, layers=layers)


def forward(layers, x):
    """Reference forward pass (what agent.c does): ReLU between layers, none on the output."""
    x = np.asarray(x, np.float32)
    for k, (W, b) in enumerate(layers):
        x = x @ W.T + b
        if k < len(layers) - 1:
            x = np.maximum(x, 0)
    return x


def layers_from_state_dict(sd):
    """PyTorch nn.Sequential(Linear, ReLU, Linear, ReLU, Linear) -> [(W, b), ...] in layer order."""
    idx = sorted({int(k.split(".")[0]) for k in sd if k.endswith(".weight")})
    return [(np.asarray(sd[f"{i}.weight"], np.float32), np.asarray(sd[f"{i}.bias"], np.float32)) for i in idx]


def convert_checkpoint(pt_path, out_path, ticks=6, walls_kill=0):
    """Convert a best.pt written by train_dqn.TorchDQN.save() into a .snk file."""
    import torch
    ck = torch.load(pt_path, map_location="cpu")
    sd = {k: v.cpu().numpy() for k, v in ck["model"].items()}
    write_agent(out_path, layers_from_state_dict(sd), ticks=ticks, walls_kill=walls_kill)
    return out_path


def describe(path):
    a = read_agent(path)
    shapes = " -> ".join([str(a["layers"][0][0].shape[1])] + [str(W.shape[0]) for W, _ in a["layers"]])
    return (f"{path}: network {shapes} | decides every {a['ticks']} ticks | trained with walls "
            f"{'KILL' if a['walls_kill'] else 'WRAP'} | sim_version {a['sim_version']} | "
            f"{sum(W.size + b.size for W, b in a['layers']):,} parameters")


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("convert"); c.add_argument("pt"); c.add_argument("out")
    c.add_argument("--ticks", type=int, default=6); c.add_argument("--walls-kill", type=int, default=0)
    i = sub.add_parser("info"); i.add_argument("file")
    a = ap.parse_args()
    if a.cmd == "convert":
        print(describe(convert_checkpoint(a.pt, a.out, a.ticks, a.walls_kill)))
    else:
        print(describe(a.file))

"""
train_dqn.py - Double DQN for the Snake simulation.

The training LOOP (train) only talks to an 'agent' object with four methods, so everything
except the neural network is plain numpy:

    agent.act_greedy(obs[n, OBS_DIM]) -> int array[n]
    agent.update(batch)               -> float loss      (batch = obs, act, rew, next_obs, done)
    agent.save(path) / agent.load(path)

TorchDQN below is the real agent. PyTorch is imported lazily, so this file can be imported
(and the loop tested) on a machine without torch.

Command line:   python train_dqn.py --src . --out runs/exp1 --steps 1500000
"""
import argparse
import csv
import itertools
import os
import time
from collections import deque
from dataclasses import dataclass, asdict

import numpy as np

from snake_env import (EnvConfig, RewardConfig, SnakeVecEnv, evaluate, build_library, load_library,
                       format_metrics, chaser_policy, OBS_DIM, N_ACTIONS)


# ------------------------------------------------------------------ config -----
@dataclass
class TrainConfig:
    total_steps: int = 1_500_000      # decision steps summed over all envs
    n_envs: int = 8
    gamma: float = 0.99
    lr: float = 5e-4
    batch_size: int = 256
    buffer_size: int = 200_000
    warmup_steps: int = 5_000         # random-ish experience before learning starts
    updates_per_step: float = 0.25    # gradient updates per environment step
    tau: float = 0.005                # soft target-network update rate
    hidden: int = 128
    eps_start: float = 1.0
    eps_end: float = 0.05
    eps_decay_steps: int = 300_000    # linear, measured in environment steps
    eval_every: int = 25_000
    eval_episodes: int = 20
    train_seed_start: int = 1_000_000 # training seeds count up from here ...
    eval_seed_start: int = 10_000     # ... evaluation seeds are 10_000..10_019, never used in training
    max_minutes: float = 0.0          # stop gracefully after this long (0 = no limit)
    seed: int = 0


# ------------------------------------------------------------ replay buffer -----
class ReplayBuffer:
    def __init__(self, capacity, obs_dim):
        self.cap = capacity
        self.obs = np.zeros((capacity, obs_dim), np.float32)
        self.next_obs = np.zeros((capacity, obs_dim), np.float32)
        self.act = np.zeros(capacity, np.int64)
        self.rew = np.zeros(capacity, np.float32)
        self.done = np.zeros(capacity, np.float32)
        self.size = 0
        self.pos = 0

    def add_batch(self, obs, act, rew, next_obs, done):
        for i in range(len(obs)):
            j = self.pos
            self.obs[j], self.act[j], self.rew[j] = obs[i], act[i], rew[i]
            self.next_obs[j], self.done[j] = next_obs[i], float(done[i])
            self.pos = (self.pos + 1) % self.cap
            self.size = min(self.size + 1, self.cap)

    def sample(self, batch_size, rng):
        idx = rng.integers(0, self.size, batch_size)
        return self.obs[idx], self.act[idx], self.rew[idx], self.next_obs[idx], self.done[idx]


# --------------------------------------------------------------- torch agent ----
class TorchDQN:
    """Double DQN with a Huber loss, gradient clipping and a soft-updated target network."""

    def __init__(self, obs_dim=OBS_DIM, n_actions=N_ACTIONS, hidden=128, lr=5e-4, gamma=0.99,
                 tau=0.005, device=None, seed=0):
        import torch
        import torch.nn as nn
        self.torch, self.F = torch, torch.nn.functional
        torch.manual_seed(seed)
        self.device = torch.device(device or ("cuda" if torch.cuda.is_available() else "cpu"))
        self.gamma, self.tau = gamma, tau

        def make():
            return nn.Sequential(nn.Linear(obs_dim, hidden), nn.ReLU(),
                                 nn.Linear(hidden, hidden), nn.ReLU(),
                                 nn.Linear(hidden, n_actions)).to(self.device)
        self.online, self.target = make(), make()
        self.target.load_state_dict(self.online.state_dict())
        self.opt = torch.optim.Adam(self.online.parameters(), lr=lr)
        self.obs_dim, self.n_actions, self.hidden = obs_dim, n_actions, hidden

    def act_greedy(self, obs):
        torch = self.torch
        with torch.no_grad():
            x = torch.as_tensor(obs, dtype=torch.float32, device=self.device)
            return self.online(x).argmax(dim=1).cpu().numpy()

    def update(self, batch):
        torch, F = self.torch, self.F
        obs, act, rew, next_obs, done = (torch.as_tensor(x, device=self.device) for x in batch)
        with torch.no_grad():
            best = self.online(next_obs).argmax(dim=1, keepdim=True)          # online net PICKS the action ...
            next_q = self.target(next_obs).gather(1, best).squeeze(1)         # ... target net EVALUATES it
            target = rew + self.gamma * (1.0 - done) * next_q
        q = self.online(obs).gather(1, act.unsqueeze(1)).squeeze(1)
        loss = F.smooth_l1_loss(q, target)
        self.opt.zero_grad(set_to_none=True)
        loss.backward()
        torch.nn.utils.clip_grad_norm_(self.online.parameters(), 10.0)
        self.opt.step()
        with torch.no_grad():
            for p, tp in zip(self.online.parameters(), self.target.parameters()):
                tp.mul_(1.0 - self.tau).add_(p, alpha=self.tau)
        return float(loss.item())

    def save(self, path, extra=None):
        self.torch.save({"model": self.online.state_dict(), "obs_dim": self.obs_dim,
                         "hidden": self.hidden, "extra": extra or {}}, path)

    def load(self, path):
        ck = self.torch.load(path, map_location=self.device)
        self.online.load_state_dict(ck["model"])
        self.target.load_state_dict(ck["model"])

    def export_onnx(self, path):
        """Input is named 'state' and the output 'q_values', batch size is flexible."""
        torch = self.torch
        model = self.online.to("cpu").eval()
        dummy = torch.zeros(1, self.obs_dim, dtype=torch.float32)
        kwargs = dict(input_names=["state"], output_names=["q_values"],
                      dynamic_axes={"state": {0: "batch"}, "q_values": {0: "batch"}}, opset_version=17)
        try:
            torch.onnx.export(model, dummy, path, dynamo=False, **kwargs)   # classic exporter
        except TypeError:                                                   # older torch: no 'dynamo' argument
            torch.onnx.export(model, dummy, path, **kwargs)
        self.online.to(self.device)

    def export_agent(self, path, ticks=6, walls_kill=0):
        """Write a .snk file that the game loads directly (see agent_file.py).
        ticks / walls_kill must be the EnvConfig values the agent was trained with."""
        import agent_file as af
        sd = {k: v.detach().cpu().numpy() for k, v in self.online.state_dict().items()}
        af.write_agent(path, af.layers_from_state_dict(sd), ticks=ticks, walls_kill=walls_kill)

    def verify_agent_file(self, path, n=256, tol=1e-5):
        """Re-read the .snk file and compare its outputs with this network on random inputs."""
        import agent_file as af
        torch = self.torch
        x = np.random.default_rng(0).uniform(-1, 1, (n, self.obs_dim)).astype(np.float32)
        with torch.no_grad():
            ref = self.online(torch.as_tensor(x, device=self.device)).cpu().numpy()
        out = af.forward(af.read_agent(path)["layers"], x)
        err = float(np.abs(out - ref).max())
        assert err <= tol * max(1.0, float(np.abs(ref).max())), f".snk output differs from PyTorch by {err}"
        return err

    def verify_onnx(self, path, n=256, tol=1e-4):
        """Compare the exported file against this network on random inputs (needs onnxruntime)."""
        import onnxruntime as ort
        torch = self.torch
        x = np.random.default_rng(0).uniform(-1, 1, (n, self.obs_dim)).astype(np.float32)
        with torch.no_grad():
            ref = self.online(torch.as_tensor(x, device=self.device)).cpu().numpy()
        sess = ort.InferenceSession(path, providers=["CPUExecutionProvider"])
        out = sess.run(["q_values"], {"state": x})[0]
        err = float(np.abs(out - ref).max())
        assert err <= tol * max(1.0, float(np.abs(ref).max())), f"ONNX output differs from PyTorch by {err}"
        return err


# --------------------------------------------------------------- the loop ------
def train(agent, lib, cfg, out_dir, env_cfg=None, reward_cfg=None, log=print):
    """Collect experience from n_envs games, learn from replay, evaluate greedily every
    cfg.eval_every steps, and keep the checkpoint with the best EVALUATION result."""
    env_cfg, reward_cfg = env_cfg or EnvConfig(), reward_cfg or RewardConfig()
    os.makedirs(out_dir, exist_ok=True)
    rng = np.random.default_rng(cfg.seed)
    seeds = itertools.count(cfg.train_seed_start)
    eval_seeds = list(range(cfg.eval_seed_start, cfg.eval_seed_start + cfg.eval_episodes))
    deadline = time.time() + cfg.max_minutes * 60 if cfg.max_minutes else None

    env = SnakeVecEnv(lib, cfg.n_envs, lambda: next(seeds), env_cfg, reward_cfg)
    buf = ReplayBuffer(cfg.buffer_size, OBS_DIM)

    csv_path = os.path.join(out_dir, "log.csv")
    fields = ["step", "minutes", "eps", "loss", "train_food", "train_ret", "eval_food", "eval_ret",
              "eval_steps", "eval_tail", "eval_died", "eval_timeout", "eval_cap"]
    with open(csv_path, "w", newline="") as f:
        csv.DictWriter(f, fields).writeheader()

    recent_food, recent_ret = deque(maxlen=100), deque(maxlen=100)
    losses = []
    credit, total, next_eval = 0.0, 0, cfg.eval_every
    best = (-1.0, -1.0)
    t0 = time.time()
    greedy = lambda o: agent.act_greedy(o)                  # noqa: E731
    log(f"training on {cfg.n_envs} envs, {cfg.total_steps:,} steps | walls_kill={env_cfg.walls_kill} | config={asdict(cfg)}")

    try:
        while total < cfg.total_steps:
            eps = max(cfg.eps_end, cfg.eps_start - (cfg.eps_start - cfg.eps_end) * total / cfg.eps_decay_steps)
            obs_before = env.obs.copy()
            actions = greedy(obs_before)
            explore = rng.random(cfg.n_envs) < eps
            actions = np.where(explore, rng.integers(0, N_ACTIONS, cfg.n_envs), actions)

            next_obs, rew, term, trunc, ended = env.step(actions)
            # done = TERMINAL only. A truncated (timed-out) episode was still alive, so the
            # learner must keep bootstrapping from next_obs.
            buf.add_batch(obs_before, actions, rew, next_obs, term)
            total += cfg.n_envs
            for e in ended:
                recent_food.append(e["food"])
                recent_ret.append(e["ret"])

            if total >= cfg.warmup_steps and buf.size >= cfg.batch_size:
                credit += cfg.n_envs * cfg.updates_per_step
                while credit >= 1.0:
                    losses.append(agent.update(buf.sample(cfg.batch_size, rng)))
                    credit -= 1.0

            stop = deadline is not None and time.time() > deadline
            if total >= next_eval or total >= cfg.total_steps or stop:
                next_eval += cfg.eval_every
                m = evaluate(lib, greedy, eval_seeds, env_cfg, reward_cfg)
                minutes = (time.time() - t0) / 60
                row = dict(step=total, minutes=round(minutes, 2), eps=round(eps, 3),
                           loss=round(float(np.mean(losses)), 5) if losses else "",
                           train_food=round(float(np.mean(recent_food)), 2) if recent_food else "",
                           train_ret=round(float(np.mean(recent_ret)), 2) if recent_ret else "",
                           eval_food=round(m["food"], 2), eval_ret=round(m["ret"], 2),
                           eval_steps=round(m["steps"], 1), eval_tail=round(m["tail"], 1),
                           eval_died=m["died"], eval_timeout=m["timeout"], eval_cap=m["cap"])
                with open(csv_path, "a", newline="") as f:
                    csv.DictWriter(f, fields).writerow(row)
                losses = []
                agent.save(os.path.join(out_dir, "last.pt"))
                marker = ""
                if (m["food"], m["ret"]) > best:
                    best = (m["food"], m["ret"])
                    agent.save(os.path.join(out_dir, "best.pt"), extra=dict(step=total, eval=m))
                    marker = "  <- new best"
                log(f"[{total:>9,}] {minutes:5.1f} min eps {eps:.2f} loss {row['loss']} | train food {row['train_food']} "
                    f"| EVAL {format_metrics(m)}{marker}")
            if stop:
                log("time limit reached, stopping")
                break
    finally:
        env.close()
    return dict(best_eval_food=best[0], steps=total, out_dir=out_dir)


# -------------------------------------------------------------------- CLI ------
def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=".", help="folder with sim_dll.c (library is built there if missing)")
    ap.add_argument("--lib", default=None, help="path to an existing libsnake_sim.so")
    ap.add_argument("--out", default="runs/exp1")
    ap.add_argument("--steps", type=int, default=TrainConfig.total_steps)
    ap.add_argument("--n-envs", type=int, default=TrainConfig.n_envs)
    ap.add_argument("--walls-kill", type=int, default=0)
    ap.add_argument("--max-minutes", type=float, default=0.0)
    ap.add_argument("--device", default=None)
    ap.add_argument("--seed", type=int, default=0)
    a = ap.parse_args()

    lib_path = a.lib or os.path.join(a.src, "libsnake_sim.so")
    if not os.path.exists(lib_path):
        lib_path = build_library(a.src, lib_path)
    lib = load_library(lib_path)

    cfg = TrainConfig(total_steps=a.steps, n_envs=a.n_envs, max_minutes=a.max_minutes, seed=a.seed)
    agent = TorchDQN(hidden=cfg.hidden, lr=cfg.lr, gamma=cfg.gamma, tau=cfg.tau, device=a.device, seed=cfg.seed)
    result = train(agent, lib, cfg, a.out, EnvConfig(walls_kill=a.walls_kill))
    print(result)

    agent.load(os.path.join(a.out, "best.pt"))
    snk_path = os.path.join(a.out, "agent.snk")
    agent.export_agent(snk_path, ticks=EnvConfig().ticks, walls_kill=a.walls_kill)
    print("exported", snk_path, "| max difference vs torch:", agent.verify_agent_file(snk_path))
    onnx_path = os.path.join(a.out, "snake_dqn.onnx")
    agent.export_onnx(onnx_path)
    print("exported", onnx_path)
    try:
        print("onnxruntime vs torch max difference:", agent.verify_onnx(onnx_path))
    except ImportError:
        print("onnxruntime not installed: skipped the export check (pip install onnxruntime)")


if __name__ == "__main__":
    main()

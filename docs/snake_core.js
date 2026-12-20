// snake_core.js - JavaScript port of sim.c and agent.c. float32 maths is emulated with Math.fround
// so the port matches the C simulation exactly (checked by test_web_core.py).
(function (root) {
'use strict';
const f = Math.fround;
const DT = f(0.016666668), SEG = 1.5, TURN = 3.5, RAY = 40, LIMX = 83.5, LIMY = 38.5;
const DIR = [[0, 1], [0, -1], [-1, 0], [1, 0]];                 // up, down, left, right
const FOOD = ['#45FFB7', '#D445FF'];
const roundf = x => (x < 0 ? -Math.round(-x) : Math.round(x));
const clamp = (lo, v, hi) => (v > hi ? hi : v < lo ? lo : v);
const hit = (ax, ay, ah, bx, by, bh) => f(ax + ah) > f(bx - bh) && f(ax - ah) < f(bx + bh) &&
                                         f(ay + ah) > f(by - bh) && f(ay - ah) < f(by + bh);

class Sim {
  constructor(seed, wallsKill = 0) { this.walls_kill = wallsKill; this.reset(seed); }
  // ---- random numbers (xorshift32, same stream as the C code) ----
  u32() { let x = this.rng; x ^= x << 13; x ^= x >>> 17; x ^= x << 5; return (this.rng = x >>> 0); }
  rand() { return (this.u32() >>> 8) * (1 / 16777216); }
  range(a, b) { return f(a + f(this.rand() * f(b - a))); }
  randInt(n) { return n <= 0 ? 0 : this.u32() % n; }
  color() { const r = 64 + this.randInt(192), g = 64 + this.randInt(192), b = 64 + this.randInt(192); return `rgb(${r},${g},${b})`; }
  // ---- setup ----
  reset(seed) {
    let x = Math.imul((seed + 0x9E3779B9) >>> 0, 2654435761) >>> 0 || 2463534242;
    for (let i = 0; i < 4; i++) { x ^= x << 13; x ^= x >>> 17; x ^= x << 5; x >>>= 0; }
    this.rng = x >>> 0; this.high_score = 0;
    this.AX = 85; this.AY = 40; this.HH = 1.5; this.FMIN = 0.75; this.FMAX = 2.5;
    const mx = f(this.AX - this.FMAX), my = f(this.AY - this.FMAX);
    this.rw = f(f(mx * 2) / 20); this.rh = f(f(my * 2) / 10);
    this.rmin = new Float32Array(400); this.rmax = new Float32Array(400); this.occ = new Uint8Array(200);
    for (let r = 0, i = 0; r < 10; r++) for (let c = 0; c < 20; c++, i++) {
      this.rmin[2 * i] = f(-mx + f(c * this.rw)); this.rmin[2 * i + 1] = f(-my + f(r * this.rh));
      this.rmax[2 * i] = f(this.rmin[2 * i] + this.rw); this.rmax[2 * i + 1] = f(this.rmin[2 * i + 1] + this.rh);
    }
    this.tail = new Float32Array(2048); this.hist = new Float32Array(8192);
    this.newRound();
  }
  newRound() {                                                   // keeps high score, rng and wall mode
    this.game_over = false; this.hx = -20; this.hy = 0; this.dir = 3; this.lrx = -20; this.lry = 0;
    this.speed = 30; this.hcolor = '#50E66A'; this.tail_count = 7; this.lives = 3; this.score = 0;
    this.food_eaten = 0; this.q = []; this.dist = TURN; this.hc = 0;
    for (let k = 40; k >= 1; k--) this.push(f(this.hx - f(k * SEG)), this.hy);
    this.updateTail();
    this.fhs = 2.5; this.pulse = -1; this.fci = 0; this.fcolor = FOOD[0];
    this.spawn();
  }
  push(x, y) { const i = 2 * (this.hc % 4096); this.hist[i] = x; this.hist[i + 1] = y; this.hc++; }
  updateTail() {
    for (let i = 0; i < this.tail_count; i++) {
      const idx = this.hc - (i + 1);
      if (idx >= 0) { const j = 2 * (idx % 4096); this.tail[2 * i] = this.hist[j]; this.tail[2 * i + 1] = this.hist[j + 1]; }
    }
  }
  region(x, y) {
    const mx = f(this.AX - this.FMAX), my = f(this.AY - this.FMAX);
    const c = clamp(0, Math.floor(f(f(x + mx) / this.rw)), 19), r = clamp(0, Math.floor(f(f(y + my) / this.rh)), 9);
    return r * 20 + c;
  }
  spawn() {
    this.occ.fill(0);
    for (let i = 0; i < this.tail_count; i++) this.occ[this.region(this.tail[2 * i], this.tail[2 * i + 1])] = 1;
    this.occ[this.region(this.hx, this.hy)] = 1;
    const free = []; for (let i = 0; i < 200; i++) if (!this.occ[i]) free.push(i);
    const id = free.length ? free[this.randInt(free.length)] : this.randInt(200);
    this.fx = this.range(this.rmin[2 * id], this.rmax[2 * id]);
    this.fy = this.range(this.rmin[2 * id + 1], this.rmax[2 * id + 1]);
  }
  queueDir(d) {                                                  // only 90-degree turns are accepted
    if (d < 0 || d > 3 || this.q.length >= 3) return;
    const ref = this.q.length ? this.q[this.q.length - 1] : this.dir;
    if ((ref >> 1) !== (d >> 1)) this.q.push(d);
  }
  // ---- one fixed tick; returns event flags (1 ate, 2 lost a life, 4 round over) ----
  tick() {
    if (this.game_over) return 0;
    let ev = 0;
    if (this.q.length && this.dist >= TURN) { this.dir = this.q.shift(); this.dist = 0; }
    const d = DIR[this.dir];
    this.hx = f(this.hx + f(f(d[0] * this.speed) * DT));
    this.hy = f(this.hy + f(f(d[1] * this.speed) * DT));
    this.dist = f(this.dist + f(this.speed * DT));
    if (this.walls_kill) {
      if (this.hx > LIMX || this.hx < -LIMX || this.hy > LIMY || this.hy < -LIMY) { this.game_over = true; return 4; }
    } else {
      let w = false;
      if (this.hx > LIMX) { this.hx = f(this.hx - f(2 * LIMX)); w = true; } else if (this.hx < -LIMX) { this.hx = f(this.hx + f(2 * LIMX)); w = true; }
      if (this.hy > LIMY) { this.hy = f(this.hy - f(2 * LIMY)); w = true; } else if (this.hy < -LIMY) { this.hy = f(this.hy + f(2 * LIMY)); w = true; }
      if (w) { this.lrx = this.hx; this.lry = this.hy; }
    }
    for (let g = 0; g < 16; g++) {                               // breadcrumbs exactly SEG apart
      const dx = f(this.hx - this.lrx), dy = f(this.hy - this.lry), d2 = f(f(dx * dx) + f(dy * dy));
      if (d2 < f(SEG * SEG)) break;
      const dd = f(Math.sqrt(d2));
      this.lrx = f(this.lrx + f(f(dx / dd) * SEG)); this.lry = f(this.lry + f(f(dy / dd) * SEG));
      this.push(this.lrx, this.lry);
    }
    this.updateTail();
    for (let i = 5; i < this.tail_count; i++) {
      if (hit(this.hx, this.hy, this.HH, this.tail[2 * i], this.tail[2 * i + 1], this.HH)) {
        this.tail_count = i; this.hcolor = this.color(); this.lives--; ev |= 2;
        if (this.lives <= 0) { this.lives = 0; this.game_over = true; return ev | 4; }
        break;
      }
    }
    let size = f(this.fhs + f(f(this.pulse * 6) * DT));
    if (size >= this.FMAX || size <= this.FMIN) {
      size = size >= this.FMAX ? this.FMAX : this.FMIN; this.pulse = -this.pulse;
      this.fci = (this.fci + 1) % 2; this.fcolor = FOOD[this.fci];
    }
    this.fhs = size;
    if (hit(this.hx, this.hy, this.HH, this.fx, this.fy, this.fhs)) {
      this.food_eaten++; this.score += this.tail_count; if (this.score > this.high_score) this.high_score = this.score;
      this.speed = clamp(30, f(this.speed + f(this.tail_count / 50)), 90);
      if (this.tail_count < 1024) {
        const n = this.tail_count, s = n > 0 ? n - 1 : -1;
        this.tail[2 * n] = s >= 0 ? this.tail[2 * s] : this.hx; this.tail[2 * n + 1] = s >= 0 ? this.tail[2 * s + 1] : this.hy;
        this.tail_count++;
      }
      this.spawn(); ev |= 1;
    }
    return ev;
  }
  step(action, ticks) {                                          // what the trainer calls once per decision
    if (action >= 0) this.queueDir(action);
    let ev = 0;
    for (let t = 0; t < ticks; t++) { ev |= this.tick(); if (this.game_over) break; }
    return ev;
  }
  ray(dir) {
    const d = DIR[dir]; let best = RAY;
    for (let i = 5; i < this.tail_count; i++) {
      const rx = f(this.tail[2 * i] - this.hx), ry = f(this.tail[2 * i + 1] - this.hy);
      const along = f(f(rx * d[0]) + f(ry * d[1])), perp = Math.abs(f(f(rx * d[1]) - f(ry * d[0])));
      if (along > 0 && perp < f(this.HH * 2) && along < best) best = along;
    }
    return f(best / RAY);
  }
  obs(out = new Float32Array(18)) {                              // same 18 numbers as sim_get_obs
    let dx = f(this.fx - this.hx), dy = f(this.fy - this.hy), nx, ny;
    if (this.walls_kill) { nx = f(dx / f(2 * LIMX)); ny = f(dy / f(2 * LIMY)); }
    else {
      const px = f(2 * LIMX), py = f(2 * LIMY);
      dx = f(dx - f(px * roundf(f(dx / px)))); dy = f(dy - f(py * roundf(f(dy / py))));
      nx = f(dx / f(0.5 * px)); ny = f(dy / f(0.5 * py));
    }
    out[0] = clamp(-1, nx, 1); out[1] = clamp(-1, ny, 1);
    for (let i = 0; i < 4; i++) out[2 + i] = this.dir === i ? 1 : 0;
    out[6] = clamp(-1, f(this.hx / LIMX), 1); out[7] = clamp(-1, f(this.hy / LIMY), 1);
    out[8] = clamp(0, f(this.tail_count / 100), 1); out[9] = f(this.lives / 3);
    for (let i = 0; i < 4; i++) out[10 + i] = this.ray(i);
    if (this.walls_kill) {
      out[14] = clamp(0, f(f(LIMY - this.hy) / RAY), 1); out[15] = clamp(0, f(f(this.hy + LIMY) / RAY), 1);
      out[16] = clamp(0, f(f(this.hx + LIMX) / RAY), 1); out[17] = clamp(0, f(f(LIMX - this.hx) / RAY), 1);
    } else out[14] = out[15] = out[16] = out[17] = 1;
    return out;
  }
  info() { return [this.score, this.lives, this.tail_count, this.food_eaten, this.speed, this.hx, this.hy, this.fx, this.fy, this.game_over ? 1 : 0, this.high_score]; }
}

// ---- agent: the .snk file format of training/agent_file.py, checked like agent.c does ----
function parseAgent(buf, name = 'agent') {
  const fail = m => { throw new Error(m); };
  if (buf.byteLength < 32) fail('This file is too small to be an agent.');
  const dv = new DataView(buf);
  if (String.fromCharCode(dv.getUint8(0), dv.getUint8(1), dv.getUint8(2), dv.getUint8(3)) !== 'SNKA') fail('This is not a snake agent file (.snk).');
  const [fmt, sim, obs, nact, ticks, walls, nl] = Array.from({ length: 7 }, (_, i) => dv.getUint32(4 + 4 * i, true));
  if (fmt !== 1) fail(`Agent file format ${fmt} is not supported.`);
  if (sim !== 1) fail(`This agent was made for simulation version ${sim}, this page has version 1.`);
  if (obs !== 18 || nact !== 4) fail(`This agent expects ${obs} inputs and ${nact} actions; the game has 18 and 4.`);
  if (ticks < 1 || ticks > 60 || walls > 1 || nl < 1 || nl > 8) fail('The agent file header is not valid.');
  let off = 32, total = 0, prev = obs; const dims = [];
  if (buf.byteLength < off + 8 * nl) fail('The agent file is cut short.');
  for (let l = 0; l < nl; l++, off += 8) {
    const i = dv.getUint32(off, true), o = dv.getUint32(off + 4, true);
    if (i !== prev || o < 1 || o > 1024) fail(`Layer ${l} has an invalid size.`);
    dims.push([i, o]); total += i * o + o; prev = o;
  }
  if (prev !== nact) fail('The last layer does not match the number of actions.');
  if (buf.byteLength !== off + 4 * total) fail('The agent file has the wrong size (cut short, or extra data).');
  const data = new Float32Array(buf.slice(off)), layers = []; let p = 0;
  for (const [i, o] of dims) { layers.push({ i, o, W: data.subarray(p, p + i * o), b: data.subarray(p + i * o, p + i * o + o) }); p += i * o + o; }
  if (data.some(v => !Number.isFinite(v))) fail('The agent file contains an invalid number.');
  return { name, ticks, walls, layers };
}
function agentAct(a, obs, q) {                                   // ReLU network; best action, lowest index on a tie
  let x = obs;
  a.layers.forEach((L, k) => {
    const y = new Float32Array(L.o);
    for (let o = 0; o < L.o; o++) { let s = L.b[o]; const w = o * L.i; for (let i = 0; i < L.i; i++) s = f(s + f(L.W[w + i] * x[i])); y[o] = k < a.layers.length - 1 && s < 0 ? 0 : s; }
    x = y;
  });
  let best = 0; for (let k = 1; k < x.length; k++) if (x[k] > x[best]) best = k;
  if (q) q.set(x);
  return best;
}
root.Snake = { Sim, parseAgent, agentAct, DT };
if (typeof module !== 'undefined') module.exports = root.Snake;
})(typeof window !== 'undefined' ? window : globalThis);

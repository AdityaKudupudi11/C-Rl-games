// usage: node test_core.js trace.json agent.snk reference.json
const fs = require('fs'), S = require('./snake_core.js'), f = Math.fround;
const [trace, snk, ref] = process.argv.slice(2).map((p, i) => i === 1 ? fs.readFileSync(p) : JSON.parse(fs.readFileSync(p, 'utf8')));
let fails = 0; const check = (n, ok, d = '') => { console.log((ok ? 'PASS  ' : 'FAIL  ') + n + (d ? '  ' + d : '')); if (!ok) fails++; };

// 1 -- bit-exact replay of the C library
let sim = null, steps = 0, bad = null;
for (const op of trace) {
  if (op.op === 'reset') { if (!sim) sim = new S.Sim(op.seed, op.walls); else { sim.walls_kill = op.walls; sim.reset(op.seed); } continue; }
  const ev = sim.step(op.a, op.t); steps++;
  const o = sim.obs(), inf = sim.info();
  const same = (a, b) => a.every((v, i) => f(v) === f(b[i]));
  if (ev !== op.ev || !same(Array.from(o), op.obs) || !same(inf, op.info)) { bad = { steps, ev, want: op.ev }; break; }
}
check(`JS replay equals the C library for ${steps} steps (obs, info, events, both wall modes)`, !bad, bad ? JSON.stringify(bad) : '');

// 2 -- the agent network gives the same Q-values as the numpy reference
const ag = S.parseAgent(snk.buffer.slice(snk.byteOffset, snk.byteOffset + snk.byteLength), 'demo');
let worst = 0, mism = 0; const q = new Float32Array(4);
ref.obs.forEach((x, k) => { const a = S.agentAct(ag, Float32Array.from(x), q); q.forEach((v, i) => worst = Math.max(worst, Math.abs(v - ref.q[k][i])));
  const s = [...ref.q[k]].sort((u, v) => v - u); if (a !== ref.q[k].indexOf(s[0]) && s[0] - s[1] > 1e-4) mism++; });
check('agent Q-values match numpy', worst < 1e-3 && mism === 0, `max error ${worst.toExponential(1)}, action mismatches ${mism}`);

// 3 -- bad files are rejected with a message
const bads = { 'bad magic': b => { b[0] = 88; }, 'wrong obs size': b => { b[12] = 20; }, 'truncated': b => b.slice(0, b.length - 8) };
for (const [name, mut] of Object.entries(bads)) {
  let b = Buffer.from(snk); const r = mut(b); if (r) b = r;
  let msg = ''; try { S.parseAgent(b.buffer.slice(b.byteOffset, b.byteOffset + b.byteLength)); } catch (e) { msg = e.message; }
  check(`rejects ${name}`, msg !== '', msg);
}

// 4 -- the agent plays the JS simulation: decisions every `ticks` ticks, like the game
let rounds = 0, food = 0, seed = 5000;
const s2 = new S.Sim(seed, ag.walls); const obs = new Float32Array(18);
for (let r = 0; r < 60; r++) {
  s2.reset(seed++); let since = 0, last = 0, burst = 0;
  for (let t = 0; t < 40000 && !s2.game_over; t += ag.ticks) {
    s2.obs(obs); let a = S.agentAct(ag, obs);
    if (s2.food_eaten !== last) { last = s2.food_eaten; since = 0; } else since++;
    if (!burst && since >= 300) { burst = 8; since = 0; }
    if (burst) { a = Math.floor(Math.random() * 4); burst--; }
    s2.step(a, ag.ticks);
  }
  rounds++; food += s2.food_eaten;
}
check('agent plays the JS game well (C game gave about 88 food per round)', food / rounds > 70, `mean food per round ${(food / rounds).toFixed(1)} over ${rounds} rounds`);
console.log(fails ? `\n${fails} FAILED` : '\nALL PASSED'); process.exit(fails ? 1 : 0);

// Runs the page's scripts in Node with a fake browser: checks for runtime errors, then plays human and AI mode.
const fs = require('fs'), vm = require('vm');
const html = fs.readFileSync(process.argv[2] || 'snake.html', 'utf8');
const scripts = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map(m => m[1]);
const stub = () => new Proxy(function () {}, { get: (t, k) => k === Symbol.toPrimitive ? () => 0 : (k in t ? t[k] : stub()), apply: () => stub(), set: () => true });
const L = {}, raf = [], ctx = stub();
const el = { addEventListener() {}, getContext: () => ctx, setAttribute() {}, focus() {}, style: {}, dataset: {}, files: [] };
const g = { document: { getElementById: () => el, querySelectorAll: () => [], addEventListener: (t, fn) => { L[t] = fn; } },
  localStorage: { getItem: () => null, setItem() {} }, requestAnimationFrame: fn => raf.push(fn), atob, FileReader: class {},
  console, Math, JSON, Object, Float32Array, Uint8Array, DataView, Number, String, Array, Error };
g.window = g; vm.createContext(g);
scripts.forEach(s => vm.runInContext(s, g));
let ts = 0, errors = 0;
const run = n => { for (let i = 0; i < n; i++) { const fn = raf.shift(); ts += 16.7; try { fn(ts); } catch (e) { errors++; console.log('ERROR', e.message); break; } } };
const key = k => L.keydown({ key: k, target: { tagName: 'BODY' }, preventDefault() {} });
let s = g.window.__snake(); console.log('start      ', JSON.stringify(s));
key('ArrowUp'); run(600); s = g.window.__snake(); console.log('human 10 s ', JSON.stringify(s));
key('Tab'); run(1); s = g.window.__snake(); console.log('after Tab  ', JSON.stringify(s));
run(60 * 90); s = g.window.__snake(); console.log('AI 90 s    ', JSON.stringify(s));
key('Tab'); s = g.window.__snake(); console.log('Tab again  ', JSON.stringify(s));
const ok = errors === 0 && s.mode === 'human' && html.includes('claude:search');
console.log(ok ? 'PAGE SMOKE TEST PASSED' : 'PAGE SMOKE TEST FAILED'); process.exit(ok ? 0 : 1);

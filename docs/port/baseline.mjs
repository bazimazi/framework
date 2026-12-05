// Baseline of a built web game in headless Chrome through the DevTools protocol (task 1B-50).
// node baseline.mjs <dist dir> <seconds> <start steps JSON> [runs]
// Start steps: [{"key":"Space"}, {"click":[x,y]}, {"wait":ms}, {"hold":"ArrowLeft","ms":500}] (CSS pixels).
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';
import { spawn } from 'node:child_process';

const [dist, secondsArg, stepsArg, runsArg, query] = process.argv.slice(2);
const seconds = Number(secondsArg || 20);
const steps = JSON.parse(stepsArg || '[]');
const runs = Number(runsArg || 3);
const CHROME = 'C:/Program Files/Google/Chrome/Application/chrome.exe';
const types = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.svg': 'image/svg+xml', '.png': 'image/png', '.json': 'application/json', '.woff2': 'font/woff2', '.wasm': 'application/wasm' };

const server = http.createServer((req, res) => {
  let p = decodeURIComponent(new URL(req.url, 'http://x').pathname);
  if (p.endsWith('/')) p += 'index.html';
  const file = path.join(path.resolve(dist), p);
  if (!file.startsWith(path.resolve(dist)) || !fs.existsSync(file)) { res.writeHead(404); res.end(); return; }
  res.writeHead(200, { 'content-type': types[path.extname(file)] || 'application/octet-stream', 'cache-control': 'no-store' });
  fs.createReadStream(file).pipe(res);
});
await new Promise(r => server.listen(0, '127.0.0.1', r));
const port = server.address().port;
const sleep = ms => new Promise(r => setTimeout(r, ms));

async function once() {
  const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'bmf-baseline-'));
  const chrome = spawn(CHROME, ['--headless=new', '--remote-debugging-port=0', `--user-data-dir=${profile}`, '--no-first-run',
    '--no-default-browser-check', '--window-size=1280,720', '--autoplay-policy=no-user-gesture-required',
    ...(process.env.BASELINE_CHROME_FLAGS ? process.env.BASELINE_CHROME_FLAGS.split(' ') : []), 'about:blank'], { stdio: 'ignore' });
  let wsUrl = null;
  for (let i = 0; i < 100 && !wsUrl; i++) {
    await sleep(100);
    try {
      const [p] = fs.readFileSync(path.join(profile, 'DevToolsActivePort'), 'utf8').split('\n');
      const list = await (await fetch(`http://127.0.0.1:${p}/json/list`)).json();
      const page = list.find(t => t.type === 'page');
      if (page) wsUrl = page.webSocketDebuggerUrl;
    } catch { /* not yet */ }
  }
  const ws = new WebSocket(wsUrl);
  await new Promise(r => ws.addEventListener('open', r));
  let id = 0; const pending = new Map(); const events = [];
  ws.addEventListener('message', m => { const d = JSON.parse(m.data); if (d.id && pending.has(d.id)) { pending.get(d.id)(d); pending.delete(d.id); } else events.push(d); });
  const send = (method, params = {}) => new Promise(r => { const i = ++id; pending.set(i, r); ws.send(JSON.stringify({ id: i, method, params })); });
  const evaluate = async expr => (await send('Runtime.evaluate', { expression: expr, awaitPromise: true, returnByValue: true })).result?.result?.value;
  await send('Page.enable'); await send('Performance.enable'); await send('Runtime.enable');
  // Time every requestAnimationFrame callback of the page (its CPU work per frame: simulation,
  // canvas calls, UI updates; GPU raster is not included).
  await send('Page.addScriptToEvaluateOnNewDocument', { source: `(() => { const raf = window.requestAnimationFrame.bind(window); window.__bmf_raf = raf; window.__bmf_work = [];
    window.requestAnimationFrame = cb => raf(t => { const a = performance.now(); if (window.__bmf_first === undefined) window.__bmf_first = a; cb(t); window.__bmf_work.push(performance.now() - a); });
    const Memory = WebAssembly.Memory; WebAssembly.Memory = function (d) { const m = new Memory(d); window.__bmf_wasm_memory = m; return m; }; })();` });
  await send('Emulation.setDeviceMetricsOverride', { width: 1280, height: 720, deviceScaleFactor: 1, mobile: false });
  const t0 = Date.now();
  await send('Page.navigate', { url: `http://127.0.0.1:${port}/${query || ''}` });
  for (let i = 0; i < 200 && !events.find(e => e.method === 'Page.loadEventFired'); i++) await sleep(25);
  await sleep(1500);   // fonts, first frames
  const nav = await evaluate(`(() => { const n = performance.getEntriesByType('navigation')[0]; const p = Object.fromEntries(performance.getEntriesByType('paint').map(e => [e.name, e.startTime]));
    return { dcl: n.domContentLoadedEventEnd, load: n.loadEventEnd, fcp: p['first-contentful-paint'] ?? null, first_frame: window.__bmf_first ?? null, transfer: performance.getEntriesByType('resource').reduce((a, r) => a + (r.transferSize || 0), n.transferSize || 0) }; })()`);
  for (const s of steps) {
    if (s.wait) await sleep(s.wait);
    if (s.key || s.hold) {
      const code = s.key || s.hold; const key = code === 'Space' ? ' ' : code.startsWith('Key') ? code.slice(3).toLowerCase() : code;
      const vk = { Space: 32, Enter: 13, ArrowLeft: 37, ArrowUp: 38, ArrowRight: 39, ArrowDown: 40, Escape: 27, F8: 119 }[code] ?? key.toUpperCase().charCodeAt(0);
      await send('Input.dispatchKeyEvent', { type: 'keyDown', code, key, windowsVirtualKeyCode: vk, text: code === 'Space' ? ' ' : undefined });
      if (s.hold) await sleep(s.ms || 300);
      await send('Input.dispatchKeyEvent', { type: 'keyUp', code, key, windowsVirtualKeyCode: vk });
    }
    if (s.click) {
      const [x, y] = s.click;
      await send('Input.dispatchMouseEvent', { type: 'mousePressed', x, y, button: 'left', clickCount: 1 });
      await sleep(s.ms || 60);
      await send('Input.dispatchMouseEvent', { type: 'mouseReleased', x, y, button: 'left', clickCount: 1 });
    }
  }
  // Choice cards stop the run until picked: pick the first every 1.5 s (as the attract mode does).
  await evaluate(`(() => { setInterval(() => { for (const t of ['keydown', 'keyup']) window.dispatchEvent(new KeyboardEvent(t, { code: 'Digit1', key: '1', bubbles: true })); }, 1500); return 1; })()`);
  // Frame intervals (rAF) and main-thread busy time per frame over the window.
  await evaluate(`(() => { window.__bmf_frames = []; const f = t => { window.__bmf_frames.push(t); if (!window.__bmf_stop) window.__bmf_raf(f); }; window.__bmf_raf(f); return 1; })()`);
  await evaluate(`(() => { window.__bmf_work = []; return 1; })()`);
  const m0 = Object.fromEntries((await send('Performance.getMetrics')).result.metrics.map(m => [m.name, m.value]));
  await sleep(seconds * 1000);
  const m1 = Object.fromEntries((await send('Performance.getMetrics')).result.metrics.map(m => [m.name, m.value]));
  const frames = await evaluate(`(() => { window.__bmf_stop = 1; return window.__bmf_frames; })()`);
  const work = (await evaluate(`window.__bmf_work.filter((w, i) => true)`)).sort((x, y) => x - y);
  const wq = p => work[Math.min(work.length - 1, Math.floor(p * work.length))];
  const wasmBytes = await evaluate(`window.__bmf_wasm_memory ? window.__bmf_wasm_memory.buffer.byteLength : 0`);
  const state = await evaluate(`(() => { const g = window.__game; return g ? JSON.stringify({ mode: g.mode, dist: g.sim?.ball?.x ?? null }) : document.body.innerText.slice(0, 120); })()`);
  ws.close(); chrome.kill();
  await sleep(500);
  try { fs.rmSync(profile, { recursive: true, force: true }); } catch { }
  const dt = []; for (let i = 1; i < frames.length; i++) dt.push(frames[i] - frames[i - 1]);
  dt.sort((a, b) => a - b);
  const q = p => dt[Math.min(dt.length - 1, Math.floor(p * dt.length))];
  const n = frames.length - 1;
  return { wall_ms_to_load: null, nav, frames: n, frame_interval_ms: { p50: q(0.5), p99: q(0.99), max: dt[dt.length - 1] },
    raf_work_ms: { count: work.length, p50: wq(0.5), p99: wq(0.99), max: work[work.length - 1] },
    busy_ms_per_frame: { task: (m1.TaskDuration - m0.TaskDuration) * 1000 / n, script: (m1.ScriptDuration - m0.ScriptDuration) * 1000 / n },
    heap_mb: { used: m1.JSHeapUsedSize / 1048576, total: m1.JSHeapTotalSize / 1048576 }, wasm_memory_mb: wasmBytes / 1048576, nodes: m1.Nodes, state };
}

const results = [];
for (let r = 0; r < runs; r++) results.push(await once());
console.log(JSON.stringify(results, null, 1));
server.close();

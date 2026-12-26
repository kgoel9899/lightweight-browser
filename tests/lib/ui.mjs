// Real key presses, typing and screenshots, on Windows (SendInput) or on Linux (xdotool, for a Wine build).
import { spawn, execSync } from 'node:child_process';
import { createInterface } from 'node:readline';
import { fileURLToPath } from 'node:url';
import { mkdirSync } from 'node:fs';
import { attach, sleep, targets } from './cdp.mjs';

export const out = fileURLToPath(new URL('../out/', import.meta.url));
mkdirSync(out, { recursive: true });
const CLASS = process.env.FEATHER_CLASS || 'FeatherWindow';
let ask;
if (process.platform === 'win32') {
  const ps = spawn('powershell', ['-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', fileURLToPath(new URL('./input-windows.ps1', import.meta.url))], { stdio: ['pipe', 'pipe', 'inherit'] });
  const waiting = [];
  createInterface({ input: ps.stdout }).on('line', l => waiting.shift()?.(l));
  ask = (cmd, arg = '') => new Promise(r => { waiting.push(r); ps.stdin.write(cmd + '\t' + arg + '\n'); });
} else {
  const x = c => { try { return execSync('xdotool ' + c, { stdio: ['ignore', 'pipe', 'ignore'] }).toString().trim(); } catch { return ''; } };
  const names = { tab: 'Tab', return: 'Return', escape: 'Escape', space: 'space', prior: 'Prior', next: 'Next', end: 'End', home: 'Home', left: 'Left', right: 'Right', up: 'Up', down: 'Down', delete: 'Delete', backspace: 'BackSpace' };
  const run = {
    key: a => x('key ' + a.split('+').map(k => names[k.toLowerCase()] || (/^f\d+$/i.test(k) ? k.toUpperCase() : k)).join('+')),
    type: a => x(`type --delay 12 '${a}'`),
    title: () => x('getactivewindow getwindowname'),
    count: () => String(x('search --onlyvisible --name "Feather( .Incognito.)?$"').split('\n').filter(Boolean).length),
    front: () => 'ok', max: () => 'ok',
    click: a => x(`mousemove ${a} click 1`),
    rect: () => { const g = Object.fromEntries(x('getactivewindow getwindowgeometry --shell').split('\n').map(l => l.split('='))); return `${g.X} ${g.Y} ${+g.X + +g.WIDTH}`; },
    shot: f => execSync(`import -window root '${f}'`),
  };
  ask = async (cmd, arg = '') => run[cmd](arg);
}

export const ui = {
  key: async (k, wait = 700) => { await ask('key', k); await sleep(wait); },
  type: async (t, wait = 400) => { await ask('type', t); await sleep(wait); },
  title: () => ask('title'),
  windows: async () => +(await ask('count', CLASS)),
  front: () => ask('front', CLASS),
  maximize: () => ask('max', CLASS),
  click: (x, y) => ask('click', `${x} ${y}`),
  // The n-th extension button, counted from the right (with the memory figure switched off).
  async extension(n) { const [, top, right] = (await ask('rect')).split(' ').map(Number); await ui.click(right - 126 - 34 * n, top + 62); },
  shot: async name => { await ask('shot', out + name + '.png'); },
  async go(url, wait = 1500) { await ui.key('ctrl+l', 300); await ui.type(url, 100); await ui.key('Return', wait); },
  // A trusted click on an element, as a person would make.
  async tap(page, selector) {
    const p = await page.eval(`(r=>({x:r.x+r.width/2,y:r.y+r.height/2}))(document.querySelector(${JSON.stringify(selector)}).getBoundingClientRect())`);
    for (const type of ['mousePressed', 'mouseReleased']) await page.send('Input.dispatchMouseEvent', { type, x: p.x, y: p.y, button: 'left', clickCount: 1 });
  },
  pages: async () => (await targets()).filter(t => t.type === 'page').map(t => t.url),
};

export const results = [];
export function check(name, pass, detail) {
  results.push({ name, pass: !!pass, detail: pass ? undefined : detail });
  console.log((pass ? '  ok    ' : '  FAIL  ') + name + (pass || detail === undefined ? '' : '   got ' + JSON.stringify(detail)));
}
// Checks something that takes a moment: passes as soon as it holds, fails if it doesn't within `ms`.
export async function soon(name, test, got, ms = 15000) {
  const end = Date.now() + ms;
  let ok = await test();
  while (!ok && Date.now() < end) { await sleep(150); ok = await test(); }
  check(name, ok, ok ? undefined : await got?.());
  return ok;
}
export { attach, sleep, targets };

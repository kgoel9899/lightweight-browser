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
    glide: a => x(`mousemove ${a}`),
    click: a => x(`mousemove ${a} click 1`),
    rclick: a => x(`mousemove ${a} click 3`),
    drag: a => { const [x1, y1, x2, y2] = a.split(' ').map(Number); x(`mousemove ${x1} ${y1} mousedown 1`); for (let i = 1; i <= 10; i++) x(`mousemove ${x1 + (x2 - x1) * i / 10 | 0} ${y1 + (y2 - y1) * i / 10 | 0} sleep 0.03`); x('mouseup 1'); },
    rect: () => { const g = Object.fromEntries(x('getactivewindow getwindowgeometry --shell').split('\n').map(l => l.split('='))); return `${g.X} ${g.Y} ${+g.X + +g.WIDTH}`; },
    pixel: a => execSync(`import -window root -crop 1x1+${a.replace(' ', '+')} -depth 8 rgb:-`).toString('hex'),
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
  glide: (x, y) => ask('glide', `${x} ${y}`),
  rect: async () => (await ask('rect')).split(' ').map(Number),
  click: (x, y) => ask('click', `${x} ${y}`),
  rightClick: async (x, y) => { await ask('rclick', `${x} ${y}`); await sleep(500); },
  drag: async (...a) => { await ask('drag', a.join(' ')); await sleep(500); },
  // The middle of the n-th tab, for tabs that have their full width.
  async tab(n) { const [left, top] = (await ask('rect')).split(' ').map(Number); return [left + 8 + 236 * n - 118, top + 22]; },
  // The topmost line of the n-th tab, where a pointer pushed to the top of the screen ends up.
  async tabEdge(n) { const [x, y] = await ui.tab(n); await ui.click(x, Math.max(0, y - 22)); await sleep(500); },
  // The n-th extension button, counted from the right (with the memory figure switched off).
  async extension(n) { const [, top, right] = (await ask('rect')).split(' ').map(Number); await ui.click(right - 126 - 34 * n, top + 62); },
  // "Add to Feather" in the address bar, on a page of the Chrome Web Store.
  async addFromStore() { const [, top, right] = (await ask('rect')).split(' ').map(Number); await ui.click(right - 200, top + 62); },
  // The shield, left of the star in the address bar.
  async shield() { const [, top, right] = (await ask('rect')).split(' ').map(Number); await ui.click(right - 160, top + 62); await sleep(800); },
  // The key, left of the shield, on a site with a saved password.
  async fillLogin() { const [, top, right] = (await ask('rect')).split(' ').map(Number); await ui.click(right - 192, top + 62); await sleep(800); },
  // The popup that offers last time's tabs: is it there, and its two buttons.
  async offered() { const [, top, right] = (await ask('rect')).split(' ').map(Number); return /^(0b7a6c|5ec8b4)/i.test(await ask('pixel', `${right - 112} ${top + 180}`)); },
  async reopen() { const [, top, right] = (await ask('rect')).split(' ').map(Number); await ui.click(right - 78, top + 180); await sleep(1500); },
  async decline() { const [, top, right] = (await ask('rect')).split(' ').map(Number); await ui.click(right - 42, top + 110); await sleep(700); },
  // The colour at a point of the screen, as rrggbb.
  pixel: (x, y) => ask('pixel', `${x} ${y}`),
  shot: async name => { await ask('shot', out + name + '.png'); },
  async go(url, wait = 1500) { await ui.key('ctrl+l', 300); await ui.type(url, 100); await ui.key('Return', wait); },
  // A trusted click on an element, as a person would make.
  async tap(page, selector) {
    const p = await page.eval(`(r=>({x:r.x+r.width/2,y:r.y+r.height/2}))(document.querySelector(${JSON.stringify(selector)}).getBoundingClientRect())`);
    for (const type of ['mousePressed', 'mouseReleased']) await page.send('Input.dispatchMouseEvent', { type, x: p.x, y: p.y, button: 'left', clickCount: 1 });
  },
  pages: async () => (await targets()).filter(t => t.type === 'page' && t.url !== 'about:blank').map(t => t.url),  // not the hidden view that extensions are added through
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
// Closes the last window and waits until the engine has gone too, then starts again with an empty tab.
export async function again({ start, ended }, ...urls) {
  await ui.key('ctrl+shift+w', 500);
  await soon('closing the last window ends the browser', async () => ended(), undefined, 15000);
  for (let i = 0; i < 60 && await targets().then(() => true, () => false); i++) await sleep(250);
  await sleep(1000); start(...urls); await sleep(2500); await ui.front(); await sleep(300);
  await ui.glide(...(await ui.rect()).slice(0, 2).map(v => v + 420)); await sleep(300); // off the popup, whose button changes colour under the pointer
}
export { attach, sleep, targets };

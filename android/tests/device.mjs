// Drives a phone or an emulator through adb: real taps and typing, the screen's own list of what's on it, and DevTools for pages.
import { execFile, execFileSync } from 'node:child_process';
import { mkdirSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';

export const APP = 'io.github.kgoel9899.feather';
export const out = fileURLToPath(new URL('./out/', import.meta.url));
mkdirSync(out, { recursive: true });
export const sleep = ms => new Promise(r => setTimeout(r, ms));
export const adb = (...a) => execFileSync('adb', a, { maxBuffer: 1 << 28, stdio: ['ignore', 'pipe', 'pipe'] });
export const sh = c => { try { return adb('shell', c).toString().replace(/\r/g, ''); } catch (e) { return String(e.stdout || ''); } };
export const until = async (f, ms = 15000, every = 300) => { const end = Date.now() + ms; for (;;) { const v = await f(); if (v || Date.now() > end) return v; await sleep(every); } };

const plain = s => s.replace(/&#(\d+);/g, (_, n) => String.fromCodePoint(+n)).replace(/&quot;/g, '"').replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&apos;/g, "'").replace(/&amp;/g, '&');
/** Everything on the screen with a text or a name: [{ text, name, x, y, ... }]. */
export function screen() {
  for (let i = 0; i < 4; i++) {
    sh('rm -f /sdcard/w.xml; uiautomator dump /sdcard/w.xml');
    const x = sh('cat /sdcard/w.xml');
    if (!x.includes('<hierarchy')) continue;
    return [...x.matchAll(/<node [^>]*>/g)].map(m => {
      const g = k => plain((m[0].match(new RegExp(` ${k}="([^"]*)"`)) || [, ''])[1]);
      const [l, t, r, b] = (g('bounds').match(/\d+/g) || [0, 0, 0, 0]).map(Number);
      return { text: g('text'), name: g('content-desc'), type: g('class'), pkg: g('package'), checked: g('checked') === 'true', l, t, r, b, x: (l + r) >> 1, y: (t + b) >> 1 };
    }).filter(n => n.text || n.name);
  }
  return [];
}
/** Taps something in a page. The screen's own list doesn't always have what's inside a page. */
export async function tapIn(selector, match, process) {
  const [x, y, z] = await js(`(()=>{const r=document.querySelector(${JSON.stringify(selector)}).getBoundingClientRect();return[r.x+r.width/2,r.y+r.height/2,devicePixelRatio]})()`, match, process);
  sh('rm -f /sdcard/w.xml; uiautomator dump /sdcard/w.xml');
  const [, l, t] = sh('cat /sdcard/w.xml').match(/class="android.webkit.WebView"[^>]*bounds="\[(\d+),(\d+)\]/) || [0, 0, 270];
  sh(`input tap ${Math.round(+l + x * z)} ${Math.round(+t + y * z)}`);
  await sleep(500);
}
const same = (n, w) => w instanceof RegExp ? w.test(n.text) || w.test(n.name) : n.text === w || n.name === w;
export const see = (w, ms = 10000) => until(() => screen().find(n => same(n, w)), ms, 100);
export async function tap(w, ms = 10000) {
  const n = await see(w, ms);
  if (!n) throw new Error(`"${w}" isn't on the screen: ` + screen().map(n => n.text || n.name).join(' | ').slice(0, 600));
  sh(`input tap ${n.x} ${n.y}`);
  await sleep(500);
  return n;
}
export async function hold(w) { const n = await see(w); if (!n) throw new Error(`"${w}" isn't on the screen`); sh(`input swipe ${n.x} ${n.y} ${n.x} ${n.y} 900`); await sleep(500); }
export const type = s => sh(`input text '${s.replace(/ /g, '%s').replace(/'/g, `'\\''`)}'`);
export const key = k => sh('input keyevent ' + k);
export const back = async () => { key('KEYCODE_BACK'); await sleep(700); };
export function shot(name) { writeFileSync(out + name + '.png', adb('exec-out', 'screencap', '-p')); }

export const pids = pattern => sh('ps -A -o PID,NAME').split('\n').map(l => l.trim().split(/\s+/)).filter(p => pattern.test(p[1] || '')).map(p => +p[0]);
/** The pages a browser holds in memory, through its DevTools socket. */
let port = 9300;
const ports = new Map();
export async function targets(socket) {
  if (!ports.has(socket)) { adb('forward', `tcp:${++port}`, 'localabstract:' + socket); ports.set(socket, port); }
  try { return (await (await fetch(`http://127.0.0.1:${ports.get(socket)}/json`)).json()).filter(t => t.type === 'page').map(t => ({ ...t, port: ports.get(socket) })); } catch { return []; }
}
export const engine = (process = APP) => { const p = pids(new RegExp('^' + process.replace(/\./g, '\\.') + '$'))[0]; return p ? 'webview_devtools_remote_' + p : null; };
export const pages = async process => { const s = engine(process); return s ? targets(s) : []; };
export async function js(expression, match = () => true, process) {
  const t = await until(async () => (await pages(process)).find(match));
  if (!t) throw new Error('no such page');
  const ws = new WebSocket(t.webSocketDebuggerUrl);
  await new Promise((r, j) => { ws.onopen = r; ws.onerror = () => j(new Error('DevTools refused')); });
  try {
    const m = await Promise.race([sleep(8000).then(() => { throw new Error('the page did not answer'); }), new Promise(r => {
      ws.onmessage = e => { const m = JSON.parse(e.data); if (m.id === 1) r(m); };
      ws.send(JSON.stringify({ id: 1, method: 'Runtime.evaluate', params: { expression, awaitPromise: true, returnByValue: true, userGesture: true } }));
    })]);
    if (m.result?.exceptionDetails) throw new Error(m.result.exceptionDetails.exception?.description || 'page error');
    return m.result?.result?.value;
  } finally { ws.close(); }
}
export const at = part => t => t.url.includes(part);
export const open = url => sh(`am start -W -a android.intent.action.VIEW -d '${url}' ${APP}/.BrowserActivity`);

// The same ten sites as compare-memory.mjs, against Google Chrome with its Memory Saver switched on and set to Maximum,
// and against Brave as it comes, if it's installed.
//   node tests/compare-saver.mjs [path\to\Feather.exe]        writes tests/out/saver.json
// They wait far longer than Feather before they unload a tab, so besides the time after opening this also measures both browsers with
// every background tab unloaded: in Feather with its own menu command, in the others from chrome://discards.
import { spawn, execFileSync } from 'node:child_process';
import { mkdirSync, mkdtempSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { ui } from './lib/ui.mjs';
import { attach, targets, sleep } from './lib/cdp.mjs';
import { brave, chrome, measure, pages } from './lib/compare.mjs';

const out = fileURLToPath(new URL('./out/', import.meta.url));
mkdirSync(out, { recursive: true });
const feather = process.argv[2] || fileURLToPath(new URL('../cpp/build/Feather.exe', import.meta.url));
const dir = n => mkdtempSync(join(tmpdir(), n)), port = ['--remote-debugging-port=9222', '--remote-allow-origins=*'];
const rows = [];
const note = (name, label, pid) => { const m = measure(pid); rows.push({ name, label, ...m }); console.log(name.padEnd(28), label.padEnd(34), m.ws + ' MB in use', m.bytes + ' MB private', m.processes + ' processes'); };
const stop = async p => { try { execFileSync('taskkill', ['/PID', String(p.pid), '/T', '/F'], { stdio: 'ignore' }); } catch {} await sleep(6000); };
// Everything on a page of Chrome's own, through its nested shadow roots.
const deep = 'const all=[];(function w(r){for(const e of r.querySelectorAll("*")){all.push(e);if(e.shadowRoot)w(e.shadowRoot)}})(document);';

// saver: 2 is Memory Saver on, aggressiveness 2 is Maximum. Without it the browser keeps its own defaults.
async function chromium(name, exe, saver) {
  const d = dir('other-'), short = name.split(/\W/)[0].toLowerCase();
  const state = { internal_only_uis_enabled: true };   // chrome://discards is closed without this
  if (saver) state.performance_tuning = { high_efficiency_mode: { state: 2, aggressiveness: 2 } };
  writeFileSync(join(d, 'Local State'), JSON.stringify(state));
  const p = spawn(exe, ['--user-data-dir=' + d, '--no-first-run', '--no-default-browser-check', '--disable-default-apps', ...port, ...pages], { stdio: 'ignore' });
  await sleep(45000); await ui.key('ctrl+1', 4000); note(name, '10 tabs, just opened', p.pid);
  await sleep(135000); note(name, '3 minutes later', p.pid);
  await ui.shot('saver-' + short); await ui.key('ctrl+t'); await ui.go('chrome://settings/performance', 4000); await ui.shot('saver-' + short + '-setting');
  const s = await attach(t => /^\w+:\/\/settings/.test(t.url));
  console.log('setting:', await s.eval(`(()=>{${deep}return all.filter(e=>/RADIO/i.test(e.tagName)||e.getAttribute?.('role')==='switch'||/TOGGLE/i.test(e.tagName)).map(e=>e.tagName+':'+(e.label||e.innerText||'').slice(0,40)+':'+(e.checked??e.getAttribute('aria-checked'))).join(' | ')})()`)); s.close();
  await ui.go('chrome://discards/', 5000);
  const c = await attach(t => /^\w+:\/\/discards/.test(t.url));
  console.log('unloaded:', await c.eval(`(async()=>{${deep}const l=all.filter(e=>/^\\[?urgent discard\\]?$/i.test((e.textContent||'').trim())&&!e.children.length);const seen=[];for(const e of l){const r=e.closest('tr');const t=(r?.innerText||'').replace(/\\s+/g,' ').slice(0,60);if(/discards|wikipedia/i.test(r?.innerText||''))continue;e.click();seen.push(t);await new Promise(r=>setTimeout(r,300))}return seen.length+' of '+l.length})()`));
  await sleep(2000); await ui.shot('saver-' + short + '-discards'); c.close();
  await ui.key('ctrl+w'); await ui.key('ctrl+1', 30000); note(name, 'every background tab unloaded', p.pid);
  console.log('pages still loaded:', (await targets()).filter(t => t.type === 'page').map(t => t.url.slice(0, 40)).join(' '));
  await stop(p);
}
const p = spawn(feather, ['--data-dir=' + dir('feather-'), '--engine-args=' + port.join(' '), ...pages], { stdio: 'ignore' });
await sleep(45000); await ui.key('ctrl+1', 4000); note('Feather', '10 tabs, just opened', p.pid);
await sleep(135000); note('Feather', '3 minutes later', p.pid);
await ui.key('alt+f'); await ui.type('l'); await ui.type('f', 1500); await ui.shot('saver-feather-menu'); await sleep(30000); note('Feather', 'every background tab unloaded', p.pid); await ui.shot('saver-feather');
console.log('pages still loaded:', (await targets()).filter(t => t.type === 'page').map(t => t.url.slice(0, 40)).join(' '));
await stop(p);
if (chrome) await chromium('Chrome, Saver on Maximum', chrome, true);
if (brave) await chromium('Brave', brave, false);
writeFileSync(out + 'saver.json', JSON.stringify(rows, null, 1));
process.exit(0);

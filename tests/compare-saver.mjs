// The same ten sites as compare-memory.mjs, against Google Chrome with its Memory Saver switched on and set to Maximum,
// and against Brave as it comes, if it's installed.
//   node tests/compare-saver.mjs [path\to\Feather.exe] [--ads]        writes tests/out/saver.json
// Feather is also measured with every background tab unloaded, as after 15 minutes.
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
const kinds = pid => { try { console.log('  processes:', execFileSync('powershell', ['-NoProfile', '-Command', `(Get-CimInstance Win32_Process -Filter "name='msedgewebview2.exe'" | % { if ($_.CommandLine -match '--type=([a-z-]+)') { $matches[1] } else { 'browser' } } | Group-Object | % { "$($_.Count) $($_.Name)" }) -join ', '`]).toString().trim()); } catch {} };
const stop = async p => { try { execFileSync('taskkill', ['/PID', String(p.pid), '/T', '/F'], { stdio: 'ignore' }); } catch {} await sleep(6000); };
// Everything on a page of Chrome's own, through its nested shadow roots.
const deep = 'const all=[];(function w(r){for(const e of r.querySelectorAll("*")){all.push(e);if(e.shadowRoot)w(e.shadowRoot)}})(document);';

// saver: 2 is Memory Saver on, aggressiveness 2 is Maximum. Without it the browser keeps its own defaults.
async function chromium(name, exe, saver) {
  const d = dir('other-'), short = name.split(/\W/)[0].toLowerCase();
  if (saver) writeFileSync(join(d, 'Local State'), JSON.stringify({ performance_tuning: { high_efficiency_mode: { state: 2, aggressiveness: 2 } } }));
  const p = spawn(exe, ['--user-data-dir=' + d, '--no-first-run', '--no-default-browser-check', '--disable-default-apps', ...port, ...pages], { stdio: 'ignore' });
  await sleep(45000); await ui.key('ctrl+1', 4000); note(name, '10 tabs, just opened', p.pid);
  await sleep(135000); note(name, '3 minutes later', p.pid);
  await ui.shot('saver-' + short); await ui.key('ctrl+t'); await ui.go('chrome://settings/performance', 4000); await ui.shot('saver-' + short + '-setting');
  const s = await attach(t => /^\w+:\/\/settings/.test(t.url));
  console.log('setting:', await s.eval(`(()=>{${deep}return all.filter(e=>/RADIO/i.test(e.tagName)||e.getAttribute?.('role')==='switch'||/TOGGLE/i.test(e.tagName)).map(e=>e.tagName+':'+(e.label||e.innerText||'').slice(0,40)+':'+(e.checked??e.getAttribute('aria-checked'))).join(' | ')})()`)); s.close();
  await stop(p);
}
async function measured(name, ads) {
  const d = dir('feather-'), own = '--data-dir=' + d;
  writeFileSync(join(d, 'settings.json'), JSON.stringify({ adblock: ads }));
  // The first start ever puts the ad blocker in place, so that's done before.
  const first = spawn(feather, [own, 'https://example.com/'], { stdio: 'ignore' }); await sleep(20000); await stop(first);
  const p = spawn(feather, [own, '--engine-args=' + port.join(' '), ...pages], { stdio: 'ignore' });
  await sleep(45000); await ui.key('ctrl+1', 4000); note(name, '10 tabs, just opened', p.pid); kinds();
  await sleep(135000); note(name, '3 minutes later', p.pid); kinds();
  await ui.key('alt+f'); await ui.type('l'); await ui.type('f', 1500); await sleep(30000); note(name, 'every background tab unloaded', p.pid);
  console.log('pages still loaded:', (await targets()).filter(t => t.type === 'page').map(t => t.url.slice(0, 40)).join(' '));
  await stop(p);
}
if (process.argv.includes('--ads')) {  // only the difference the ad blocker makes
  await measured('Feather, ads blocked', true);
  await measured('Feather, ads allowed', false);
  process.exit(0);
}
await measured('Feather', true);
if (chrome) await chromium('Chrome, Saver on Maximum', chrome, true);
if (brave) await chromium('Brave', brave, false);
writeFileSync(out + 'saver.json', JSON.stringify(rows, null, 1));
process.exit(0);

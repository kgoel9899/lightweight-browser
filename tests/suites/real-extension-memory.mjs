// How much memory well-known extensions take in Feather and in Google Chrome, with one small page open.
import { spawn, execFileSync } from 'node:child_process';
import { existsSync, readFileSync, readdirSync, rmSync, mkdirSync } from 'node:fs';
import { join } from 'node:path';
import { ui, check, soon, attach, sleep } from '../lib/ui.mjs';
import { chrome } from '../lib/compare.mjs';
import { ids, add } from '../lib/web-store-extensions.mjs';

// Every process of the browser at `exe` (and the engine it started), by kind, as Task Manager counts memory.
function parts(pid) {
  const ps = `$all = Get-CimInstance Win32_Process | ? { $_.Name -match '^(feather|msedgewebview2|chrome)' } | Select-Object ProcessId,ParentProcessId,CommandLine; $perf=@{}; Get-CimInstance Win32_PerfRawData_PerfProc_Process | % { $perf[[int]$_.IDProcess]=$_.WorkingSetPrivate };
$ids=@(${pid}); do { $n=$ids.Count; $ids=@($ids + ($all | ? { $ids -contains $_.ParentProcessId } | % { $_.ProcessId }) | Select-Object -Unique) } while ($ids.Count -gt $n);
$all | ? { $ids -contains $_.ProcessId } | % { $k='browser'; if ($_.CommandLine -match '--type=([a-z-]+)') { $k=$Matches[1] }; if ($_.CommandLine -match '--extension-process') { $k='extension' }; if ($_.CommandLine -match '--utility-sub-type=([A-Za-z_.]+)') { $k=$Matches[1] }; "$k $([math]::Round($perf[[int]$_.ProcessId]/1MB)) $($_.ProcessId)" }`;
  return execFileSync('powershell', ['-NoProfile', '-Command', ps]).toString().trim().split(/\r?\n/).map(l => l.split(' ')).map(([kind, mb, id]) => ({ kind, mb: +mb, id }));
}
function report(name, pid) {
  const l = parts(pid), kinds = {};
  for (const p of l) (kinds[p.kind] ||= []).push(p.mb);
  console.log(`        ${name}: ${l.reduce((a, p) => a + p.mb, 0)} MB in ${l.length} processes: ` + Object.entries(kinds).map(([k, v]) => `${k} ${v.sort((a, b) => b - a).join('+')}`).join(', '));
}
async function heaps(port) {
  for (const t of await (await fetch(`http://127.0.0.1:${port}/json`)).json()) {
    if (!/extension:/.test(t.url)) continue;
    let mb = '?';
    try { const p = await attach(x => x.id === t.id, port); mb = Math.round(await p.eval('performance.memory?performance.memory.usedJSHeapSize:-1e6') / 1e6); } catch {}
    console.log(`          ${t.type} ${t.url.slice(0, 90)} ${t.title.slice(0, 40)}: ${mb} MB of script memory`);
  }
}
const pidOf = name => +execFileSync('powershell', ['-NoProfile', '-Command', `(Get-Process ${name} | ? { $_.MainWindowHandle -ne 0 } | Select-Object -First 1).Id`]).toString();
export default async ({ local }) => {
  const root = join(local, 'chrome/Default/Extensions');
  rmSync(root, { recursive: true, force: true }); mkdirSync(root, { recursive: true });
  for (const r of await Promise.allSettled(ids.map(i => add(root, i)))) console.log('        ' + (r.value || r.reason.message.slice(0, 120)));
  const me = pidOf('Feather');
  report('Feather, no extensions', me);
  await ui.go('feather://import', 3000);
  let p = await attach(t => t.url.endsWith('/import')); const text = () => p.eval('document.querySelector("main").innerText');
  await soon('the page says what there is to import', () => p.eval('[...document.querySelectorAll("button")].some(b=>b.textContent==="Import")'), text, 60000);
  await p.eval('[...document.querySelectorAll("input[type=checkbox]")].filter(b=>!b.checked).forEach(b=>b.click()); [...document.querySelectorAll("button")].find(b=>b.textContent==="Import").click()');
  for (let n = 0; n < 200 && /Importing/.test(await text()); n++) await sleep(1000);
  report('Feather, right after the import', me);
  await ui.go('localhost:8123/a.html', 2000);
  for (const s of [30, 60, 90]) { await sleep(s === 30 ? 30000 : 30000); report(`Feather, ${s} s later`, me); }
  await ui.shot('with-extensions'); await heaps(9222);
  report('Feather, asked about its extensions', me);

  // The same ones in Chrome, which takes them only over a pipe.
  const dirs = readdirSync(root).filter(d => /^[a-p]{32}$/.test(d)).map(d => join(root, d, '1_0')).filter(d => existsSync(join(d, 'manifest.json')));
  for (const d of dirs) rmSync(join(d, '_metadata'), { recursive: true, force: true });  // Chrome refuses a folder that has it
  const c = spawn(chrome, ['--user-data-dir=' + join(local, 'real-chrome'), '--no-first-run', '--no-default-browser-check', '--remote-debugging-pipe', '--enable-unsafe-extension-debugging', 'http://localhost:8123/a.html'], { stdio: ['ignore', 'ignore', 'ignore', 'pipe', 'pipe'] });
  let id = 0, rest = ''; const wait = new Map();
  c.stdio[4].on('data', d => { const l = (rest + d).split('\0'); rest = l.pop(); for (const m of l.map(x => JSON.parse(x))) wait.get(m.id)?.(m); });
  const send = (method, params) => new Promise(r => { wait.set(++id, r); c.stdio[3].write(JSON.stringify({ id, method, params }) + '\0'); });
  await sleep(8000);
  report('Chrome, no extensions', c.pid);
  let n = 0; for (const path of dirs) { const r = await Promise.race([send('Extensions.loadUnpacked', { path }), sleep(40000)]); if (r?.result) n++; else console.log('        Chrome: ' + JSON.stringify(r?.error || 'no answer').slice(0, 200)); }
  check('Chrome has them too', n >= dirs.length - 2, n + ' of ' + dirs.length);
  report(`Chrome, right after adding ${n}`, c.pid);
  for (const s of [30, 60, 90]) { await sleep(30000); report(`Chrome, ${s} s later`, c.pid); }
  c.kill();
};

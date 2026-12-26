// Times Feather and Google Chrome on this Windows PC: how long until a page is up, and the Speedometer 3.1 benchmark.
//   node tests/compare-speed.mjs [path\to\Feather.exe]        writes tests/out/speed.json and speed.md
import { spawn, execFileSync } from 'node:child_process';
import { createServer } from 'node:http';
import { existsSync, mkdirSync, mkdtempSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { attach, targets, sleep } from './lib/cdp.mjs';

const out = fileURLToPath(new URL('./out/', import.meta.url));
mkdirSync(out, { recursive: true });
const feather = process.argv[2] || fileURLToPath(new URL('../cpp/build/Feather.exe', import.meta.url));
const chrome = [process.env.ProgramFiles, process.env['ProgramFiles(x86)'], process.env.LOCALAPPDATA].map(d => join(d || '', 'Google/Chrome/Application/chrome.exe')).find(existsSync);
const flags = '--remote-debugging-port=9222 --remote-allow-origins=*';
let shown = null; // the page itself says when it's up
createServer((q, r) => { if (q.url === '/up') shown?.(); r.setHeader('content-type', 'text/html'); r.end(q.url === '/up' ? '' : '<title>Up</title>Up<script>requestAnimationFrame(()=>requestAnimationFrame(()=>fetch("/up")))</script>'); }).listen(8124, '127.0.0.1');
const dir = n => mkdtempSync(join(tmpdir(), n));
const browsers = [['Feather', feather, d => ['--data-dir=' + d, '--engine-args=' + flags]]];
if (chrome) browsers.push(['Chrome', chrome, d => ['--user-data-dir=' + d, '--no-first-run', '--no-default-browser-check', ...flags.split(' ')]]);
const stop = async p => { try { execFileSync('taskkill', ['/PID', String(p.pid), '/T', '/F'], { stdio: 'ignore' }); } catch { p.kill(); } await sleep(2500); };
const result = {};
for (const [name, exe, args] of browsers) {
  const d = dir(name.toLowerCase() + '-'), times = [];
  for (let i = 0; i < 6; i++) {
    const t0 = performance.now(), up = new Promise(r => { shown = r; });
    const p = spawn(exe, [...args(d), 'http://127.0.0.1:8124/'], { stdio: 'ignore' });
    const ok = await Promise.race([up.then(() => true), sleep(60000).then(() => false)]);
    if (i && ok) times.push(Math.round(performance.now() - t0)); // the first start also sets up a new profile
    await stop(p);
  }
  times.sort((a, b) => a - b);
  result[name] = { start: times[times.length >> 1], starts: times };
  console.log(name.padEnd(10), 'first page after', result[name].start, 'ms', JSON.stringify(times));
  const p = spawn(exe, [...args(d), 'https://browserbench.org/Speedometer3.1/?startAutomatically=true'], { stdio: 'ignore' });
  try {
    const page = await attach(t => t.url.includes('browserbench.org'));
    for (let i = 0; i < 100 && !result[name].speedometer; i++) { await sleep(3000); result[name].speedometer = parseFloat(await page.eval('document.querySelector("#result-number")?.textContent || ""')) || undefined; }
  } catch (e) { console.log(e.message); }
  console.log(name.padEnd(10), 'Speedometer 3.1:', result[name].speedometer);
  await stop(p);
}
writeFileSync(out + 'speed.json', JSON.stringify(result, null, 1));
const cell = (n, k, unit = '') => result[n]?.[k] ? result[n][k] + unit : '-';
const md = `| | Feather | Chrome |\n|---|---|---|\n| start to first page (middle of 5) | ${cell('Feather', 'start', ' ms')} | ${cell('Chrome', 'start', ' ms')} |\n| Speedometer 3.1 (higher is faster) | ${cell('Feather', 'speedometer')} | ${cell('Chrome', 'speedometer')} |\n`;
writeFileSync(out + 'speed.md', md); console.log(md);
process.exit(0);

// Opens the same pages in Feather and in Google Chrome on this Windows PC, one browser at a time, and adds up what each uses.
//   node tests/compare-memory.mjs [path\to\Feather.exe]        writes tests/out/memory.json and memory.md
import { spawn, execFileSync } from 'node:child_process';
import { existsSync, mkdirSync, mkdtempSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { ui } from './lib/ui.mjs';

const sleep = ms => new Promise(r => setTimeout(r, ms));
const out = fileURLToPath(new URL('./out/', import.meta.url));
mkdirSync(out, { recursive: true });
const feather = process.argv[2] || fileURLToPath(new URL('../cpp/build/Feather.exe', import.meta.url));
const chrome = [process.env.ProgramFiles, process.env['ProgramFiles(x86)'], process.env.LOCALAPPDATA].map(d => join(d || '', 'Google/Chrome/Application/chrome.exe')).find(existsSync);
const pages = ['https://en.wikipedia.org/wiki/Web_browser', 'https://github.com/torvalds/linux', 'https://developer.mozilla.org/en-US/docs/Web/JavaScript', 'https://www.bbc.com/news',
  'https://stackoverflow.com/questions', 'https://www.youtube.com/', 'https://www.theguardian.com/international', 'https://news.ycombinator.com/', 'https://www.imdb.com/', 'https://www.reddit.com/'];

// The process and everything it started: private working set (Task Manager's "Memory" column) and private bytes, in MB.
function measure(pid) {
  const ps = `$all = Get-CimInstance Win32_Process | Select-Object ProcessId,ParentProcessId,Name; $perf=@{}; Get-CimInstance Win32_PerfRawData_PerfProc_Process | % { $perf[[int]$_.IDProcess]=$_ };
$ids=@(${pid}); do { $n=$ids.Count; $ids=@($ids + ($all | ? { $ids -contains $_.ParentProcessId } | % { $_.ProcessId }) | Select-Object -Unique) } while ($ids.Count -gt $n);
$ws=0;$pb=0;$c=0; foreach($i in $ids){ $p=$perf[[int]$i]; if($p){ $ws+=$p.WorkingSetPrivate; $pb+=$p.PrivateBytes; $c++ } }; "$([math]::Round($ws/1MB)) $([math]::Round($pb/1MB)) $c"`;
  const [ws, bytes, processes] = execFileSync('powershell', ['-NoProfile', '-Command', ps]).toString().trim().split(' ').map(Number);
  return { ws, bytes, processes };
}

async function run(name, exe, args, times) {
  const p = spawn(exe, args, { stdio: 'ignore' });
  const t0 = Date.now(), r = { name, at: {} };
  for (const [label, s] of times) {
    await sleep(Math.max(0, t0 + s * 1000 - Date.now()));
    r.at[label] = measure(p.pid);
    console.log(name.padEnd(26), label.padEnd(26), r.at[label].ws + ' MB in use', r.at[label].bytes + ' MB private', r.at[label].processes + ' processes');
    if (label === full[0][0]) { await ui.key('ctrl+1', 4000); await ui.shot('real-sites-' + name.toLowerCase()); } // the same page in front in both
  }
  try { execFileSync('taskkill', ['/PID', String(p.pid), '/T', '/F'], { stdio: 'ignore' }); } catch {}
  await sleep(3000);
  return r;
}
const dir = n => mkdtempSync(join(tmpdir(), n));
const chromeArgs = () => ['--user-data-dir=' + dir('chrome-'), '--no-first-run', '--no-default-browser-check', '--disable-default-apps'];
const quick = [['one empty tab', 15]], full = [['10 tabs, just opened', 45], ['10 tabs, 3 minutes later', 180]];
const fd = dir('feather-');
writeFileSync(join(fd, 'settings.json'), JSON.stringify({ restore: false }));
const rows = [];
rows.push(await run('Feather', feather, ['--data-dir=' + fd], quick));
if (chrome) rows.push(await run('Chrome', chrome, chromeArgs(), quick));
rows.push(await run('Feather', feather, ['--data-dir=' + dir('feather-'), ...pages], full));
if (chrome) rows.push(await run('Chrome', chrome, [...chromeArgs(), ...pages], full));
const version = f => { try { return execFileSync('powershell', ['-NoProfile', '-Command', `(Get-Item '${f}').VersionInfo.ProductVersion`]).toString().trim(); } catch { return ''; } };
const info = { date: new Date().toISOString().slice(0, 10), chrome: chrome && version(chrome), pages, rows };
writeFileSync(out + 'memory.json', JSON.stringify(info, null, 1));
let md = '| | Feather | Chrome |\n|---|---|---|\n';
for (const label of [...quick, ...full].map(q => q[0])) { const g = n => { const r = rows.find(r => r.name === n && r.at[label]); return r ? r.at[label].ws + ' MB' : '-'; }; md += `| ${label} | ${g('Feather')} | ${g('Chrome')} |\n`; }
writeFileSync(out + 'memory.md', md); console.log(md);
process.exit(0);

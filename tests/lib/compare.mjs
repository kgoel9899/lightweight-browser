// What compare-memory.mjs and compare-saver.mjs share: where Chrome and Brave are, the ten sites, and how memory is measured.
import { execFileSync } from 'node:child_process';
import { existsSync } from 'node:fs';
import { join } from 'node:path';

const find = f => [process.env.ProgramFiles, process.env['ProgramFiles(x86)'], process.env.LOCALAPPDATA].map(d => join(d || '', f)).find(existsSync);
export const chrome = find('Google/Chrome/Application/chrome.exe'), brave = find('BraveSoftware/Brave-Browser/Application/brave.exe');
export const pages = ['https://en.wikipedia.org/wiki/Web_browser', 'https://github.com/torvalds/linux', 'https://developer.mozilla.org/en-US/docs/Web/JavaScript', 'https://www.bbc.com/news',
  'https://stackoverflow.com/questions', 'https://www.youtube.com/', 'https://www.theguardian.com/international', 'https://news.ycombinator.com/', 'https://www.imdb.com/', 'https://www.reddit.com/'];

// The process and everything it started: private working set (Task Manager's "Memory" column) and private bytes, in MB.
export function measure(pid) {
  const ps = `$all = Get-CimInstance Win32_Process | Select-Object ProcessId,ParentProcessId,Name; $perf=@{}; Get-CimInstance Win32_PerfRawData_PerfProc_Process | % { $perf[[int]$_.IDProcess]=$_ };
$ids=@(${pid}); do { $n=$ids.Count; $ids=@($ids + ($all | ? { $ids -contains $_.ParentProcessId } | % { $_.ProcessId }) | Select-Object -Unique) } while ($ids.Count -gt $n);
$ws=0;$pb=0;$c=0; foreach($i in $ids){ $p=$perf[[int]$i]; if($p){ $ws+=$p.WorkingSetPrivate; $pb+=$p.PrivateBytes; $c++ } }; "$([math]::Round($ws/1MB)) $([math]::Round($pb/1MB)) $c"`;
  const [ws, bytes, processes] = execFileSync('powershell', ['-NoProfile', '-Command', ps]).toString().trim().split(' ').map(Number);
  return { ws, bytes, processes };
}

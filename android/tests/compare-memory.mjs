// Opens the same ten sites in Feather and in Chrome on one Android device, one browser at a time, and adds up what each uses.
//   node android/tests/compare-memory.mjs [rounds]      needs a device where "adb root" works (an emulator with Google APIs)
// The figure is PSS, Android's own measure: a process's private memory plus its share of what it shares, swapped-out memory included.
import { writeFileSync } from 'node:fs';
import { APP, adb, key, out, pages, pids, sh, shot, sleep, targets, until } from './device.mjs';

const CHROME = 'com.android.chrome', rounds = +(process.argv[2] || 1);
// Wikipedia comes last, so the same light page is in front in both.
const sites = ['https://www.bbc.com/news', 'https://github.com/torvalds/linux', 'https://developer.mozilla.org/en-US/docs/Web/JavaScript', 'https://stackoverflow.com/questions', 'https://www.youtube.com/',
  'https://www.theguardian.com/international', 'https://news.ycombinator.com/', 'https://www.imdb.com/', 'https://www.reddit.com/', 'https://en.wikipedia.org/wiki/Web_browser'];
adb('root'); await sleep(2000); adb('wait-for-device');
sh('settings put global window_animation_scale 0; settings put global transition_animation_scale 0; settings put global animator_duration_scale 0');
sh('settings put system screen_off_timeout 1800000; svc power stayon true'); key('KEYCODE_WAKEUP'); sh('wm dismiss-keyguard');
// Chrome's welcome screens, which nobody is here to click through. Nothing else about it is changed.
sh(`echo "_ --disable-fre --no-first-run --no-default-browser-check" > /data/local/tmp/chrome-command-line; chmod 644 /data/local/tmp/chrome-command-line; am set-debug-app --persistent ${CHROME}; pm grant ${CHROME} android.permission.POST_NOTIFICATIONS`);

const browsers = {
  Feather: { app: APP, own: new RegExp('^' + APP.replace(/\./g, '\\.')), open: u => `am start -W -a android.intent.action.VIEW -d '${u}' ${APP}/.BrowserActivity`, start: `am start -W -n ${APP}/.BrowserActivity`, held: async () => (await pages()).length },
  Chrome: { app: CHROME, own: /^com\.android\.chrome/, open: u => `am start -W -a android.intent.action.VIEW -d '${u}' -n ${CHROME}/com.google.android.apps.chrome.Main --ez create_new_tab true --es com.android.browser.application_id t${Math.random().toString(36).slice(2)}`,
    start: `am start -W -n ${CHROME}/com.google.android.apps.chrome.Main`, held: async () => (await targets('chrome_devtools_remote')).length },
};
const names = () => new Map(sh('ps -A -o PID,NAME').split('\n').map(l => l.trim().split(/\s+/)).filter(p => p[1]).map(p => [+p[0], p[1]]));
let others = new Set(); // engine processes that other apps on the device were already using
function measure(b) {
  let mb = 0, n = 0; const parts = [];
  for (const [pid, name] of names()) {
    // Feather's pages run in a helper process of Android System WebView.
    if (!b.own.test(name) && !(b.app === APP && /webview.*sandboxed_process/.test(name) && !others.has(pid))) continue;
    const s = sh(`cat /proc/${pid}/smaps_rollup`), kb = k => +(s.match(new RegExp('^' + k + ':\\s+(\\d+)', 'm')) || [0, 0])[1];
    const v = (kb('Pss') + kb('SwapPss')) / 1024;
    if (!v) continue;
    mb += v; n++; parts.push([name.replace(/^.*?:/, ':'), Math.round(v)]);
  }
  return { mb: Math.round(mb), processes: n, parts };
}
const free = () => Math.round(+(sh('cat /proc/meminfo').match(/MemAvailable:\s+(\d+)/) || [0, 0])[1] / 1024);

const rows = [];
async function run(name, round) {
  const b = browsers[name], at = {};
  const note = async (label, more = {}) => { at[label] = { ...measure(b), held: await b.held(), free: free(), ...more }; console.log(`${round} ${name.padEnd(8)} ${label.padEnd(22)} ${String(at[label].mb).padStart(5)} MB  ${at[label].processes} processes  ${JSON.stringify(at[label].parts)}`); };
  sh(`am force-stop ${APP}; am force-stop ${CHROME}; pm clear ${b.app}`);
  if (name === 'Chrome') sh(`pm grant ${CHROME} android.permission.POST_NOTIFICATIONS`);
  await sleep(3000);
  others = new Set(pids(/webview.*sandboxed_process/));
  sh(b.start);
  await sleep(12000);
  await note('empty tab');
  for (const u of sites) { sh(b.open(u)); await sleep(8000); }
  await note('10 tabs, just opened');
  shot(`memory-${name.toLowerCase()}`);
  await sleep(180000);
  await note('10 tabs, 3 min later');
  shot(`memory-${name.toLowerCase()}-later`);
  key('KEYCODE_HOME');
  await sleep(30000);
  await note('app left for 30 s');
  sh(`am force-stop ${b.app}`);
  rows.push({ name, round, at });
}
const has = /package:/.test(sh('pm path ' + CHROME));
if (!has) console.log('Chrome is not on this device');
for (let r = 1; r <= rounds; r++) { await run('Feather', r); if (has) await run('Chrome', r); }
const version = p => (sh('dumpsys package ' + p).match(/versionName=(\S+)/) || [, '?'])[1];
const info = { date: new Date().toISOString().slice(0, 10), android: sh('getprop ro.build.version.release').trim(), ram: sh('cat /proc/meminfo').split('\n')[0], chrome: has && version(CHROME), webview: (sh('dumpsys webviewupdate').match(/Current WebView package.*\(([^)]*)\)/) || [, '?'])[1], sites, rows };
writeFileSync(out + 'memory.json', JSON.stringify(info, null, 1));
let md = '| | Feather | Chrome |\n|---|---|---|\n';
for (const l of Object.keys(rows[0].at)) md += `| ${l} | ${['Feather', 'Chrome'].map(n => rows.filter(r => r.name === n).map(r => r.at[l].mb + ' MB').join(', ') || '-').join(' | ')} |\n`;
writeFileSync(out + 'memory.md', md);
console.log(md, JSON.stringify({ ...info, rows: undefined, sites: undefined }));
process.exit(0);

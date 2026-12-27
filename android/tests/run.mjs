// node android/tests/run.mjs        with a phone or an emulator connected (adb devices) and Feather installed.
// It clears Feather's data on that phone first.
import { createServer } from 'node:http';
import { createServer as createSecure } from 'node:https';
import { execFileSync } from 'node:child_process';
import { mkdtempSync, readFileSync, writeFileSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { APP, adb, at, back, engine, hold, js, key, open, out, pages, pids, screen, see, sh, shot, sleep, tap, tapIn, type, until } from './device.mjs';

const site = new URL('./site/', import.meta.url), seen = [];
const answer = (q, r) => {
  const p = new URL(q.url, 'http://x').pathname.slice(1);
  seen.push({ path: p, cookie: q.headers.cookie || '', agent: q.headers['user-agent'] });
  if (p === 'file.bin') { r.writeHead(200, { 'content-type': 'application/octet-stream', 'content-disposition': 'attachment; filename="feather-test.bin"' }); r.end(Buffer.alloc(1000, 7)); return; }
  if (/^p\d+$/.test(p)) { r.writeHead(200, { 'content-type': 'text/html' }); r.end(`<!doctype html><meta name=viewport content="width=device-width"><title>Page ${p.slice(1)}</title><h1>Page ${p.slice(1)}</h1>`); return; }
  try { const b = readFileSync(new URL(p, site)); r.writeHead(200, { 'content-type': 'text/html; charset=utf-8' }); r.end(b); } catch { r.writeHead(404); r.end('not found'); }
};
createServer(answer).listen(8123, '127.0.0.1');
const cert = mkdtempSync(tmpdir() + '/cert-');
execFileSync('openssl', ['req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '2', '-subj', '/CN=localhost', '-addext', 'subjectAltName=DNS:localhost', '-keyout', cert + '/k', '-out', cert + '/c'], { stdio: 'ignore' });
createSecure({ key: readFileSync(cert + '/k'), cert: readFileSync(cert + '/c') }, answer).listen(8443, '127.0.0.1');
for (const p of [8123, 8443]) adb('reverse', `tcp:${p}`, `tcp:${p}`);

const S = 'http://localhost:8123/', results = [];
const check = (name, pass, detail = '') => { results.push({ name, pass: !!pass, detail: pass ? '' : String(detail) }); console.log((pass ? '  ok    ' : '  FAIL  ') + name + (pass ? '' : '   ' + detail)); };
const part = async (name, f) => { console.log(name); try { await f(); } catch (e) { check(name + ' ran to the end', false, e.message); try { shot('error-' + name.replace(/\W+/g, '-')); } catch {} await calm(); } };
const calm = async () => { for (let i = 0; i < 4 && !screen().some(n => n.name === 'Address bar'); i++) await back(); };
const tabs = async () => { await tap(/switch tabs$/); const l = screen(); const r = l.filter(n => /(·| )?(in front|in memory|no memory)$/.test(n.text) && n.type.endsWith('TextView')).map(n => n.text); return r; };
const menu = async item => { await tap('Menu'); await tap(item); };
// A busy emulator drops keys, so look at what arrived before going on.
const write = async s => { for (let i = 0; i < 4; i++) { await sleep(600); type(s); if (await until(() => screen().some(n => n.type.endsWith('EditText') && n.text === s), 5000, 400)) return; if (screen().some(n => n.name === 'Clear')) await tap('Clear'); } throw new Error('typing "' + s + '" did not work'); };
// The Go key of the emulator's own keyboard, as a finger would hit it. If the keyboard isn't up, the Enter key does.
const goKey = async () => { if (/mInputShown=true/.test(sh('dumpsys input_method'))) sh('input tap 992 2060'); else key('KEYCODE_ENTER'); return until(() => !screen().some(n => n.name === 'Clear'), 6000, 400); };
const address = async s => { await tap('Address bar'); await write(s); if (!await goKey()) key('KEYCODE_ENTER'); };
const start = () => sh(`am start -W -n ${APP}/.BrowserActivity`);

const root = adb('root').toString();
await sleep(2000);
adb('wait-for-device');
const canLook = !/cannot run as root/.test(root);
for (const p of [8123, 8443]) adb('reverse', `tcp:${p}`, `tcp:${p}`);
sh(`pm clear ${APP}`);
sh('settings put global window_animation_scale 0; settings put global transition_animation_scale 0; settings put global animator_duration_scale 0');
sh('cmd uimode night no; settings put system accelerometer_rotation 0; settings put secure immersive_mode_confirmations confirmed; logcat -c');
key('KEYCODE_WAKEUP'); sh('wm dismiss-keyguard');
for (let i = 0; i < 6 && screen().some(n => /isn't responding/.test(n.text)); i++) await tap('Wait', 2000).catch(() => {}); // the phone's own trouble, not ours

await part('Start', async () => {
  const s = start();
  check('starts', /Status: ok/.test(s), s);
  console.log('        ' + (s.match(/TotalTime: \d+/) || [''])[0] + ' ms');
  check('shows the new tab page', await see('Feather') && await see(/^Search Google or type/), screen().map(n => n.text).join('|'));
  check('an empty tab starts no engine', !pids(/sandboxed_process/).length || !(await pages()).length);
  shot('new-tab');
});
await part('Pages', async () => {
  await address('localhost:8123/long.html');
  check('opens a typed address', await until(async () => (await pages()).some(at('long.html'))), JSON.stringify(await pages()));
  check('shows the site in the address bar', await see('localhost'));
  await sleep(800);
  await tapIn('#next', at('long.html'));
  check('follows a link', await until(async () => (await pages()).some(at('two.html'))));
  await back();
  check('goes back', await until(async () => (await pages()).some(at('long.html'))));
  await menu('Forward');
  check('goes forward', await until(async () => (await pages()).some(at('two.html'))));
  const ua = seen.find(s => s.path === 'long.html').agent;
  check('tells sites what it is', /Chrome\/\d+/.test(ua) && /Feather\/1\.0$/.test(ua) && !/wv|Version\/4/.test(ua), ua);
  await tapIn('a[target]', at('two.html'));
  await sleep(1500);
  check('a link can open a new tab', await see('2 tabs, switch tabs'), screen().map(n => n.name).join('|'));
  await back();
  check('Back closes it again', await see('1 tab, switch tabs') && (await pages()).some(at('two.html')));
  await back(); await back();
  check('Back ends at the new tab page', await see(/^Search Google or type/));
  check('and the page is gone from memory', !(await pages()).length, JSON.stringify(await pages()));
});
await part('Address bar', async () => {
  await tap('Address bar');
  await write('long');
  const hit = await see('Long page');
  check('finds pages in the history', hit, screen().map(n => n.text).join('|'));
  shot('address-bar');
  await tap('Long page');
  check('opens the one you pick', await until(async () => (await pages()).some(at('long.html'))));
});
await part('Enter key', async () => {
  await tap('Address bar');
  await write('localhost:8123/p9');
  key('KEYCODE_ENTER');
  check('Enter on a keyboard opens the address too', await until(async () => (await pages()).some(at('/p9'))), screen().map(n => n.text).join('|'));
  await back();
});
await part('Find in page', async () => {
  await menu('Find in page');
  await write('feather');
  check('counts the matches', await see('1 of 10'), screen().map(n => n.text).join('|'));
  shot('find');
  await tap('Next match');
  check('goes to the next one', await see('2 of 10'));
  await tap('Close find');
});
await part('Memory saver', async () => {
  await js('scrollTo(0,2400),1', at('long.html'));
  await sleep(500);
  for (let i = 1; i <= 5; i++) { open(S + 'p' + i); await sleep(900); }
  check('each link from another app gets a tab', await see('6 tabs, switch tabs'));
  await sleep(17000);
  const live = await pages();
  check('only three of six tabs still hold a page', live.length === 3, live.map(t => t.url).join(' '));
  const l = await tabs();
  check('the tab list says which', l.filter(t => /freed, no memory/.test(t)).length === 3 && l.filter(t => /in memory$/.test(t)).length === 2, l.join('|'));
  shot('tabs');
  await tap('Free them now');
  await sleep(1500);
  check('the rest can be freed by hand', (await pages()).length === 1, (await pages()).length);
  await tap('Long page');
  const y = await until(() => js('Math.round(scrollY)', at('long.html')).then(y => y > 0 && y, () => 0), 8000);
  check('a freed tab comes back at the same place', Math.abs(y - 2400) < 60, 'at ' + y);
  await back();
  await sleep(500);
  check('and still knows the way back', await see(/^Search Google or type/));
  open(S + 'form.html');
  await sleep(1500);
  await tapIn('#f', at('form.html'));
  type('hello');
  await back(); // the keyboard
  open(S + 'sound.html');
  await sleep(1500);
  await tapIn('#play', at('sound.html'));
  await sleep(500);
  open(S + 'p6'); await sleep(800); open(S + 'p7'); await sleep(800); open(S + 'p8');
  await sleep(17000);
  const kept = await pages();
  check('a tab with typed text is left alone', kept.some(at('form.html')), kept.map(t => t.url).join(' '));
  check('a tab that plays sound is left alone', kept.some(at('sound.html')), kept.map(t => t.url).join(' '));
  const t0 = await js('a.currentTime', at('sound.html')); await sleep(1500);
  const t1 = await js('a.currentTime', at('sound.html'));
  check('and goes on playing', t1 - t0 > 0.8, `${t0} ${t1}`);
  await js('a.pause(),1', at('sound.html'));
  key('KEYCODE_HOME');
  await sleep(4000);
  const away = await pages();
  check('leaving the app frees the other tabs', away.length === 2 && away.some(at('p8')) && away.some(at('form.html')), away.map(t => t.url).join(' '));
  start(); await sleep(1000);
});
await part('Bookmarks and history', async () => {
  await menu('Bookmark this page');
  await menu('Bookmarks');
  check('the page is in the bookmarks', await see('Page 8'));
  await back();
  await menu('History');
  check('history lists what was opened', await see('Second page', 3000) || await see('Today'), screen().map(n => n.text).join('|'));
  shot('history');
  await back();
});
await part('Downloads', async () => {
  open(S + 'two.html');
  await sleep(1500);
  await tapIn('a[href$=bin]', at('two.html'));
  if (+sh('getprop ro.build.version.sdk') < 29) await tap(/^allow$/i); // Android 9 asks before an app may write to Downloads
  check('downloads a file', await until(() => /1000/.test(sh('ls -l /sdcard/Download/feather-test.bin')), 20000), sh('ls -l /sdcard/Download'));
  await tapIn('#made', at('two.html')); shot('made-file');
  check('saves a file the page made', await until(() => /made here/.test(sh('cat /sdcard/Download/feather-*.txt /sdcard/Download/made*')), 10000), sh('ls -l /sdcard/Download'));
  await menu('Downloads');
  check('lists it', await see('feather-test.bin'));
  await back();
  await tapIn('a[href^=tel]', at('two.html'));
  check('asks before opening another app', await see('Open another app?'));
  shot('dialog');
  await tap('Stay here');
  await js('pick.click(),1', at('two.html'));
  await sleep(2500);
  check('a page can ask for a file', /documentsui|photopicker|providers.media/i.test(sh('dumpsys activity activities | grep -m3 -i resumedactivity')), sh('dumpsys activity activities | grep -m3 -i resumedactivity'));
  await calm();
});
await part('Errors', async () => {
  open('http://localhost:1/');
  check('says when a page cannot be opened', await see("This page can't be opened"));
  shot('error-page');
  open('https://localhost:8443/long.html');
  check('stops at a bad certificate', await see(/security certificate isn't from anyone/), screen().map(n => n.text).join('|'));
  check('and shows nothing of the page', !screen().some(n => /Paragraph/.test(n.text)));
});
await part('Whole screen', async () => {
  open(S + 'sound.html');
  await sleep(1500);
  await until(() => js('document.readyState', at('sound.html')).then(s => s === 'complete', () => false));
  await tapIn('#wide', at('sound.html'));
  await sleep(1000);
  check('a page can fill the screen', await until(() => !screen().some(n => n.name === 'Address bar'), 8000), screen().map(n => n.text || n.name).join('|'));
  await back();
  check('Back ends it', await see('Address bar'));
});
await part('Incognito', async () => {
  await js('document.cookie="who=me;max-age=9999",1', at('sound.html'));
  const before = sh(`cat /data/data/${APP}/files/history.tsv`);
  await menu('New incognito tab');
  check('opens its own window', await see('Incognito'));
  await address('localhost:8123/form.html?private');
  const P = APP + ':incognito';
  check('opens pages', await until(async () => (await pages(P)).some(at('private')), 15000), JSON.stringify(await pages(P)));
  check('without the cookies of the normal window', !seen.filter(s => s.path === 'form.html').at(-1).cookie);
  if (canLook) {
    check('writes nothing to the history', sh(`cat /data/data/${APP}/files/history.tsv`) === before);
    check('keeps its data in a folder of its own', /incognito/.test(sh(`ls /data/data/${APP}`)), sh(`ls /data/data/${APP}`));
  }
  const l = await tabs();
  check('has its own tabs', l.length === 1, l.join('|'));
  await tap(/^Close Form/);
  await sleep(2500);
  check('closing the last tab ends it', !pids(/feather:incognito$/).length, sh('ps -A | grep feather'));
  if (canLook) check('and deletes its data', !/incognito/i.test(sh(`ls /data/data/${APP} /data/data/${APP}/cache`)), sh(`ls /data/data/${APP} /data/data/${APP}/cache`));
});
await part('Restart', async () => {
  start(); await sleep(1500);
  const before = +(screen().find(n => /switch tabs$/.test(n.name)) || { name: '0' }).name.split(' ')[0];
  key('KEYCODE_HOME'); await sleep(1500);
  sh(`am force-stop ${APP}`);
  start(); await sleep(3000);
  const now = +(screen().find(n => /switch tabs$/.test(n.name)) || { name: '0' }).name.split(' ')[0];
  check('brings the tabs back', before > 1 && (now === before || now === before - 1), before + ' then ' + now); // an empty tab isn't kept
  check('but loads only the one in front', (await pages()).length <= 1, (await pages()).length);
});
await part('Engine trouble', async () => {
  open(S + 'long.html');
  await until(async () => (await pages()).some(at('long.html')));
  if (!canLook) return;
  const p = pids(/sandboxed_process.*/).join(' ');
  sh('kill -9 ' + p);
  await sleep(3000);
  check('survives when Android takes the engine back', pids(new RegExp('^' + APP + '$')).length === 1);
  check('and shows the page again', await until(() => js('document.title', at('long.html')).then(t => t === 'Long page', () => false), 15000));
});
await part('Look', async () => {
  sh('cmd uimode night yes');
  await sleep(2500);
  check('goes dark without losing the page', (await pages()).some(at('long.html')));
  shot('dark-page');
  await menu('Settings');
  check('settings open', await see('Search engine') || await see('Memory'));
  shot('dark-settings');
  await back();
  await tap('Menu'); shot('dark-menu'); await back();
  sh('cmd uimode night no');
  await sleep(1500);
  sh('settings put system user_rotation 1');
  await sleep(2000);
  check('turns sideways without loading again', (await pages()).some(at('long.html')) && await see('Address bar'));
  shot('sideways');
  sh('settings put system user_rotation 0');
  await sleep(1500);
});
await part('Real sites', async () => {
  sh(`pm clear ${APP}`);
  for (const u of ['https://en.wikipedia.org/wiki/Feather', 'https://github.com/torvalds/linux', 'https://www.bbc.com/news', 'https://news.ycombinator.com/']) { open(u); await sleep(6000); }
  check('open', (await pages()).some(t => /Hacker News/.test(t.title)), (await pages()).map(t => t.title).join(' | '));
  shot('real-site');
  await tap(/switch tabs$/);
  shot('real-tabs');
  await back();
  open('https://accounts.google.com/');
  check("Google's sign-in page opens", await see(/^(Sign in|Email or phone)$/, 20000), screen().map(n => n.text).join('|'));
  shot('google-sign-in');
  await menu('New tab');
  await sleep(800);
  shot('new-tab-used');
});
const crash = sh('logcat -d -b crash').split('\n').filter(l => l.includes('AndroidRuntime') || l.includes('DEBUG')).slice(0, 40).join('\n');
check('no crash in the phone\'s log', !/FATAL EXCEPTION[\s\S]*feather/.test(crash), '\n' + crash);
writeFileSync(out + 'results.json', JSON.stringify(results, null, 1));
writeFileSync(out + 'log.txt', sh(`logcat -d -v brief *:W | tail -400`));
const bad = results.filter(r => !r.pass).length;
console.log(`${results.length - bad} passed, ${bad} failed`);
process.exit(bad ? 1 : 0);

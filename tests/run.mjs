// node tests/run.mjs <suite> [<suite> ...]      FEATHER = the command that starts the build (default cpp/build/Feather.exe)
//                                              FEATHER_CLASS = the class of its windows (default FeatherWindow)
import { spawn } from 'node:child_process';
import { createServer } from 'node:http';
import { readFile, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { makeChrome } from './lib/fixtures.mjs';
import { mkdirSync, writeFileSync } from 'node:fs';
import { ui, results, check, sleep, targets, out } from './lib/ui.mjs';

const site = fileURLToPath(new URL('./site/', import.meta.url));
export const server = createServer(async (q, r) => {
  const p = new URL(q.url, 'http://x').pathname.slice(1) || 'a.html';
  try { if (p.includes('..')) throw 0; const b = await readFile(site + p); r.writeHead(200, { 'content-type': p.endsWith('.png') ? 'image/png' : 'text/html; charset=utf-8' }); r.end(b); }
  catch { r.writeHead(404); r.end('not found'); }
}).listen(8123, '127.0.0.1');

const exe = process.env.FEATHER || fileURLToPath(new URL('../cpp/build/Feather.exe', import.meta.url));
const data = process.env.FEATHER_DATA || join(tmpdir(), 'feather-test');
const local = process.env.FEATHER_DATA_LOCAL || data;   // the same folder as this script sees it (it differs under Wine)
if (!process.env.KEEP) await rm(local, { recursive: true, force: true }).catch(() => {});
mkdirSync(local, { recursive: true });
const suites = process.argv.slice(2);
writeFileSync(join(local, 'settings.json'), JSON.stringify({ showMemory: false, sleepAfter: suites.includes('memory-saver') ? 5 : suites.includes('real-demo') ? 15 : 60 }));
const chrome = await makeChrome(join(local, 'chrome'));
const engine = '--remote-debugging-port=9222 --remote-allow-origins=* ' + (process.env.FEATHER_ENGINE_ARGS || '');
setTimeout(async () => { console.log('took too long'); await Promise.race([ui.shot('error-timeout'), sleep(3000)]); process.exit(3); }, suites.some(s => s.startsWith('real-ext')) ? 600000 : 240000).unref();
const t0 = Date.now();
let gone, app;
function start(...urls) {
  gone = null;
  app = spawn(exe, ['--engine-args=' + engine, '--data-dir=' + data, '--chrome-dir=' + data + (process.platform === 'win32' || process.env.FEATHER_DATA ? '\\' : '/') + 'chrome', ...urls], { stdio: 'ignore' });
  app.on('exit', c => { gone = c; });
  app.on('error', e => { console.log(e.message); process.exit(2); });
}
start('http://localhost:8123/a.html');
let up = false;
for (let i = 0; i < 120 && !up && gone === null; i++) { up = await targets().then(l => l.some(t => t.url.includes('8123')), () => false); if (!up) await sleep(250); }
console.log('looking for the first page');
check('starts and opens a page', up, gone === null ? 'no page after 30 s' : 'exit code ' + gone);
if (up) console.log('        first page after ' + (Date.now() - t0) + ' ms');
await sleep(1200);
await ui.front();
for (const s of up ? suites : []) {
  console.log(s);
  try { await (await import(`./suites/${s}.mjs`)).default({ chrome, start, ended: () => gone !== null, local, seen: f => data + (process.platform === 'win32' || process.env.FEATHER_DATA ? '\\' : '/') + f }); }
  catch (e) { check(s + ' ran to the end', false, e.message); await ui.shot('error-' + s); console.log('        open: ' + await targets().then(l => l.map(t => t.type + ' ' + t.url).join(', '), e => e.message)); }
}
check('still running at the end', gone === null, 'exit code ' + gone);
const bad = results.filter(r => !r.pass).length;
console.log(await readFile(join(local, 'feather.log'), 'utf8').catch(() => 'nothing in the log'));
console.log(`${results.length - bad} passed, ${bad} failed`);
await writeFile(out + `results-${suites.join('+')}.json`, JSON.stringify(results, null, 1));
app.kill();
// The next run clears the data folder, so the engine has to be gone by then.
for (let i = 0; i < 40 && await targets().then(() => true, () => false); i++) await sleep(250);
if (process.platform === 'win32') await sleep(2000);
process.exit(bad ? 1 : 0);

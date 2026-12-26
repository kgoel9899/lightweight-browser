// node tests/run.mjs <suite> [<suite> ...]      FEATHER = the command that starts the build (default cpp/build/Feather.exe)
import { spawn } from 'node:child_process';
import { createServer } from 'node:http';
import { readFile, rm, writeFile } from 'node:fs/promises';
import { tmpdir } from 'node:os';
import { join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { ui, results, check, sleep, targets, out } from './lib/ui.mjs';

const site = fileURLToPath(new URL('./site/', import.meta.url));
export const server = createServer(async (q, r) => {
  const p = new URL(q.url, 'http://x').pathname.slice(1) || 'a.html';
  try { if (p.includes('..')) throw 0; const b = await readFile(site + p); r.writeHead(200, { 'content-type': p.endsWith('.png') ? 'image/png' : 'text/html; charset=utf-8' }); r.end(b); }
  catch { r.writeHead(404); r.end('not found'); }
}).listen(8123, '127.0.0.1');

const exe = process.env.FEATHER || fileURLToPath(new URL('../cpp/build/Feather.exe', import.meta.url));
const data = process.env.FEATHER_DATA || join(tmpdir(), 'feather-test');
if (!process.env.FEATHER_DATA) await rm(data, { recursive: true, force: true }).catch(() => {});
const engine = '--remote-debugging-port=9222 --remote-allow-origins=* ' + (process.env.FEATHER_ENGINE_ARGS || '');
const t0 = Date.now();
const app = spawn(exe, ['--engine-args=' + engine, '--data-dir=' + data, 'http://localhost:8123/a.html'], { stdio: 'ignore' });
let gone = null;
app.on('exit', c => { gone = c; });
app.on('error', e => { console.log(e.message); process.exit(2); });
let up = false;
for (let i = 0; i < 120 && !up && gone === null; i++) { up = await targets().then(l => l.some(t => t.url.includes('8123')), () => false); if (!up) await sleep(250); }
check('starts and opens a page', up, gone === null ? 'no page after 30 s' : 'exit code ' + gone);
if (up) console.log('        first page after ' + (Date.now() - t0) + ' ms');
await sleep(1200);
await ui.front();
for (const s of up ? process.argv.slice(2) : []) {
  console.log(s);
  try { await (await import(`./suites/${s}.mjs`)).default(); }
  catch (e) { check(s + ' ran to the end', false, e.message); await ui.shot('error-' + s); }
}
check('still running at the end', gone === null, 'exit code ' + gone);
const bad = results.filter(r => !r.pass).length;
console.log(`${results.length - bad} passed, ${bad} failed`);
await writeFile(out + 'results.json', JSON.stringify(results, null, 1));
app.kill();
process.exit(bad ? 1 : 0);

// The import with real extensions from the Chrome Web Store, laid out as Chrome keeps them, and with no website open.
import { createHash } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { mkdirSync, readFileSync, writeFileSync, existsSync } from 'node:fs';
import { join } from 'node:path';
import { ui, check, soon, attach, sleep } from '../lib/ui.mjs';
const ids = `ghbmnnjooekpmoecnnnilnnbdlolhkhi fmkadmapgofadopljbjfkapdkoienihi kbfnbcaeplbcioakkpcpgfkobkghlhen eimadpbcbfnmbkopoojfekhnkhdbieeh
  bcjindcccaagfpapjjmafapmmgkkhgoa gighmmpiobklfepjocnamgkkbiglidom efaidnbmnnnibpcajpcglclefindmkaj ddkjiahejlhfcafbddmgiahcphecmpfh
  nkbihfbeogaeaoehlefnkodbefgpgknn lmhkpmbekcpmknklioeibfkpmmfibljd cfhdojbkjhnklbpkdaibdccddilifddb oldceeleldhonbafppcapldpdifcinji
  dhdgffkkebhmkfjojejmpbldmpobfkfo liecbddmkiiihnedobmlmillhodjkdmb`.split(/\s+/);
// A package is "Cr24", a version, and a header with the keys it's signed with; then an ordinary zip file.
function keyOf(head, id) {
  const fields = b => { const r = []; for (let i = 0; i < b.length;) { let n = 0, s = 0, c; do { c = b[i++]; n += (c & 127) * 2 ** s; s += 7; } while (c & 128); let l = 0; s = 0; do { c = b[i++]; l += (c & 127) * 2 ** s; s += 7; } while (c & 128); r.push([n >> 3, b.subarray(i, i + l)]); i += l; } return r; };
  for (const [n, proof] of fields(head)) if (n === 2) for (const [k, key] of fields(proof))
    if (k === 1 && [...createHash('sha256').update(key).digest('hex').slice(0, 32)].map(c => 'abcdefghijklmnop'[parseInt(c, 16)]).join('') === id) return key.toString('base64');
}
async function add(root, id) {
  const r = await fetch(`https://clients2.google.com/service/update2/crx?response=redirect&os=win&arch=x64&prod=chromiumcrx&prodversion=140.0.0.0&acceptformat=crx3&x=id%3D${id}%26uc`);
  const b = Buffer.from(await r.arrayBuffer());
  if (b.subarray(0, 4).toString() !== 'Cr24') throw new Error(id + ': ' + r.status);
  const n = b.readUInt32LE(8), dir = join(root, id, '1_0');
  mkdirSync(dir, { recursive: true });
  writeFileSync(dir + '.zip', b.subarray(12 + n));
  execFileSync(process.env.SystemRoot + '\\System32\\tar.exe', ['-xf', dir + '.zip', '-C', dir]);
  const f = join(dir, 'manifest.json'), m = JSON.parse(readFileSync(f, 'utf8').replace(/^\uFEFF/, ''));
  writeFileSync(f, JSON.stringify({ ...m, key: keyOf(b.subarray(12, 12 + n), id) }));
  return `${id} ${m.version} ${Math.round(b.length / 1024)} KB, Manifest V${m.manifest_version}`;
}
export default async ({ local }) => {
  const root = join(local, 'chrome/Default/Extensions');
  for (const r of await Promise.allSettled(ids.map(i => add(root, i)))) console.log('        ' + (r.value || r.reason));
  await ui.go('feather://import', 3000);  // takes the place of the only website
  const p = await attach(t => t.url.endsWith('/import')), text = () => p.eval('document.querySelector("main").innerText');
  await soon('the page says what there is to import', () => p.eval('[...document.querySelectorAll("button")].some(b=>b.textContent==="Import")'), text, 60000);
  await p.eval('[...document.querySelectorAll("input[type=checkbox]")].filter(b=>!b.checked).forEach(b=>b.click()); [...document.querySelectorAll("button")].find(b=>b.textContent==="Import").click()');
  const t0 = Date.now(), list = () => { const f = join(local, 'Profiles/Default/extensions.json'); try { return JSON.parse(readFileSync(f, 'utf8')); } catch { return []; } };
  let n = -1, busy = true, last = '';
  while (busy && Date.now() - t0 < 300000) {
    await sleep(250);
    const l = list(); if (l.length !== n) { n = l.length; console.log(`        ${((Date.now() - t0) / 1000).toFixed(1)} s: ${n} added, the last is ${l.at(-1)?.name}`); }
    const t = await text(); busy = /Importing/.test(t); const at = /Importing \d+ of \d+: [^\n]*/.exec(t)?.[0]; if (at && at !== last) console.log(`        ${((Date.now() - t0) / 1000).toFixed(1)} s: ${last = at}`);
  }
  await ui.shot('real-extensions'); console.log('        ' + (await text()).replace(/\s*\n\s*/g, ' | ').slice(-2500));
  check('the import ends', !busy, `still at it after 5 minutes, with ${n} added`);
};

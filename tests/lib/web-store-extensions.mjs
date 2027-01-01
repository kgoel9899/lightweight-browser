// Well-known extensions from the Chrome Web Store, unpacked as Chrome keeps them.
import { createHash } from 'node:crypto';
import { execFileSync } from 'node:child_process';
import { mkdirSync, readFileSync, writeFileSync, existsSync } from 'node:fs';
import { join } from 'node:path';
export const ids = `ghbmnnjooekpmoecnnnilnnbdlolhkhi fmkadmapgofadopljbjfkapdkoienihi kbfnbcaeplbcioakkpcpgfkobkghlhen eimadpbcbfnmbkopoojfekhnkhdbieeh
  bcjindcccaagfpapjjmafapmmgkkhgoa gighmmpiobklfepjocnamgkkbiglidom efaidnbmnnnibpcajpcglclefindmkaj ddkjiahejlhfcafbddmgiahcphecmpfh
  nkbihfbeogaeaoehlefnkodbefgpgknn lmhkpmbekcpmknklioeibfkpmmfibljd cfhdojbkjhnklbpkdaibdccddilifddb oldceeleldhonbafppcapldpdifcinji
  dhdgffkkebhmkfjojejmpbldmpobfkfo liecbddmkiiihnedobmlmillhodjkdmb`.split(/\s+/);
// A package is "Cr24", a version, and a header with the keys it's signed with; then an ordinary zip file.
function keyOf(head, id) {
  const fields = b => { const r = []; for (let i = 0; i < b.length;) { let n = 0, s = 0, c; do { c = b[i++]; n += (c & 127) * 2 ** s; s += 7; } while (c & 128); let l = 0; s = 0; do { c = b[i++]; l += (c & 127) * 2 ** s; s += 7; } while (c & 128); r.push([n >> 3, b.subarray(i, i + l)]); i += l; } return r; };
  for (const [n, proof] of fields(head)) if (n === 2) for (const [k, key] of fields(proof))
    if (k === 1 && [...createHash('sha256').update(key).digest('hex').slice(0, 32)].map(c => 'abcdefghijklmnop'[parseInt(c, 16)]).join('') === id) return key.toString('base64');
}
export async function add(root, id) {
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

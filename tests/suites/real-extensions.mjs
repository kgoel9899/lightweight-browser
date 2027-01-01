// The import with real extensions from the Chrome Web Store, laid out as Chrome keeps them, and with no website open.
import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { ui, check, soon, attach, sleep } from '../lib/ui.mjs';
import { ids, add } from '../lib/web-store-extensions.mjs';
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

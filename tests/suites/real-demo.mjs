// Not a test: records the clip on the front page. Makes tests/out/demo.mp4 (needs FFMPEG) and demo.json, which says when each step begins.
import { rmSync, writeFileSync } from 'node:fs';
import { spawn } from 'node:child_process';
import { join } from 'node:path';
import { ui, attach, sleep, out } from '../lib/ui.mjs';
import { session } from '../lib/fixtures.mjs';

const steps = [];
let t0 = 0, film;
const step = name => { steps.push([+((Date.now() - t0) / 1000).toFixed(2), name]); console.log('        ' + steps.at(-1).join(' ')); };
const record = () => new Promise(r => {
  const [w, h] = process.platform === 'win32' ? [1280, 752] : [1280, 800];
  const from = process.platform === 'win32' ? ['-f', 'gdigrab', '-framerate', '20', '-draw_mouse', '1', '-video_size', `${w}x${h}`, '-i', 'desktop'] : ['-f', 'x11grab', '-framerate', '20', '-video_size', `${w}x${h}`, '-i', ':99'];
  film = spawn(process.env.FFMPEG || 'ffmpeg', ['-y', ...from, '-c:v', 'libx264', '-preset', 'ultrafast', '-crf', '10', '-pix_fmt', 'yuv444p', out + 'demo.mp4'], { stdio: ['pipe', 'ignore', 'pipe'] });
  film.stderr.on('data', d => { if (!t0 && /frame=/.test(d)) { t0 = Date.now(); r(); } });
  setTimeout(() => { if (!t0) { t0 = Date.now(); r(); } }, 8000).unref();
});
const slowly = async t => { for (const c of t) await ui.type(c, 70); };
// Moves to an element of a page and clicks it.
const press = async (p, find) => {
  const [left, top] = await ui.rect();
  const b = await p.eval(`(e=>{e.scrollIntoView({block:"nearest"});const r=e.getBoundingClientRect();return [r.x+r.width/2,r.y+r.height/2,innerHeight,outerHeight]})(${find})`);
  const bar = top + (process.env.DEMO_TOP ? +process.env.DEMO_TOP : 84);
  await ui.glide(Math.round(left + b[0]), Math.round(bar + b[1])); await sleep(350); await ui.click(Math.round(left + b[0]), Math.round(bar + b[1]));
};
const button = t => `[...document.querySelectorAll("button")].find(b=>b.textContent===${JSON.stringify(t)})`;
const sites = ['https://en.wikipedia.org/wiki/Feather', 'https://www.rust-lang.org/', 'https://docs.python.org/3/', 'https://www.gutenberg.org/'];

export default async ({ local }) => {
  // What the made-up Chrome has: a few bookmarks, a dark theme and two open tabs.
  const prof = join(local, 'chrome/Default'), put = (f, v) => writeFileSync(join(prof, f), typeof v === 'object' && !Buffer.isBuffer(v) ? JSON.stringify(v) : v);
  const link = (id, name, url) => ({ id: String(id), name, type: 'url', url, date_added: '13370000000000000' });
  writeFileSync(join(local, 'chrome/Local State'), JSON.stringify({ profile: { info_cache: { Default: { name: 'Your Chrome', user_name: '' } } } }));
  put('Bookmarks', { version: 1, roots: { bookmark_bar: { id: '1', name: 'Bookmarks bar', type: 'folder', children: [link(4, 'Wikipedia', 'https://en.wikipedia.org/wiki/Main_Page'), link(5, 'Rust', 'https://www.rust-lang.org/'), link(6, 'Python docs', 'https://docs.python.org/3/'), link(7, 'Project Gutenberg', 'https://www.gutenberg.org/')] },
    other: { id: '2', name: 'Other bookmarks', type: 'folder', children: [] }, synced: { id: '3', name: 'Mobile bookmarks', type: 'folder', children: [] } } });
  put('Preferences', { bookmark_bar: { show_on_all_tabs: true }, browser: { theme: { color_scheme: 2 } } });
  put('Secure Preferences', { default_search_provider_data: { template_url_data: { short_name: 'DuckDuckGo', keyword: 'duckduckgo.com', url: 'https://duckduckgo.com/?q={searchTerms}' } } });
  put('Sessions/Session_13370000000000000', session([['https://www.w3.org/', 'W3C'], ['https://isocpp.org/', 'Standard C++']]));
  rmSync(join(prof, 'Extensions'), { recursive: true, force: true });

  await ui.maximize(); await sleep(800);
  await ui.go('feather://history', 1500);
  const h = await attach(t => t.url.endsWith('/history'));
  await h.eval('[...document.querySelectorAll("main button")].filter(b => /remove|delete/i.test(b.textContent + b.ariaLabel) && !/all|clear/i.test(b.textContent)).forEach(b => b.click())'); await sleep(500); h.close();
  // Every page once, so that the recording shows Feather and not the network.
  for (const u of sites) await ui.go(u, 5000);
  await ui.key('ctrl+t', 800); await ui.key('ctrl+1', 500); await ui.key('ctrl+w', 1500);
  const [left, top] = await ui.rect();
  await ui.glide(left + 640, top + 560);

  await record(); await sleep(1200);
  step('address'); await slowly('feath'); await sleep(900); await ui.key('Down', 900); await ui.key('Return', 600);
  const w = await attach(t => t.url.includes('wiki/Feather'));   // without the banner that asks for donations
  for (let i = 0; i < 12; i++) { await w.eval('document.querySelectorAll("#siteNotice,.cn-fundraising,#centralNotice").forEach(e=>e.remove())').catch(() => {}); await sleep(200); }
  step('tabs');
  for (const u of sites.slice(1)) { await ui.key('ctrl+t', 500); await slowly(u.replace(/^https:\/\/(www\.)?/, '').slice(0, 6)); await sleep(350); await ui.key('Return', 2200); }
  step('drag');
  const [x, y] = await ui.tab(4), [x2] = await ui.tab(2); await ui.glide(x, y); await sleep(300); await ui.drag(x, y, x2, y); await sleep(1200);
  step('reopen'); await ui.key('ctrl+w', 1300); await ui.key('ctrl+shift+t', 2500);
  step('find'); await ui.key('ctrl+1', 1500); await ui.key('ctrl+f', 600); await slowly('feather'); await sleep(900); await ui.key('Return', 800); await ui.key('Return', 1200); await ui.key('Escape', 500);
  step('import'); await ui.key('ctrl+t', 500); await ui.go('feather://import', 1800);
  let p = await attach(t => t.url.endsWith('/import'));
  await press(p, button('Import')); await sleep(4000);
  step('memory'); await ui.go('feather://memory', 7000);
  await ui.shot('demo-last');
  step('end');
  film.stdin.write('q'); await new Promise(r => film.on('exit', r));
  writeFileSync(out + 'demo.json', JSON.stringify(steps));
};

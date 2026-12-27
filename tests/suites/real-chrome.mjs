import { spawn, execFileSync } from 'node:child_process';
import { existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { ui, check, soon, attach, sleep } from '../lib/ui.mjs';
import { chrome } from '../lib/compare.mjs';
// The import, against files that the installed Google Chrome writes itself, while it's still running.
const text = 'document.querySelector("main").innerText';
export default async ({ local }) => {
  const dir = join(local, 'chrome'), prof = join(dir, 'Default');
  rmSync(dir, { recursive: true, force: true }); mkdirSync(prof, { recursive: true });
  writeFileSync(join(prof, 'Preferences'), JSON.stringify({ bookmark_bar: { show_on_all_tabs: true }, browser: { theme: { color_scheme: 1 }, show_home_button: true } }));
  const c = spawn(chrome, ['--user-data-dir=' + dir, '--no-first-run', '--no-default-browser-check', '--remote-debugging-port=9333', '--remote-allow-origins=*', 'http://localhost:8123/a.html', 'https://example.com/'], { stdio: 'ignore' });
  await sleep(6000);
  // Zoom is changed in Chrome itself, so that it writes it its own way.
  await ui.key('ctrl+plus', 1000);
  let p = await attach(t => t.type === 'page' && !/^(chrome|devtools)/.test(t.url), 9333);
  await p.send('Page.navigate', { url: 'http://localhost:8123/b.html?second-page' });
  await sleep(14000);  // Chrome saves its settings every ten seconds
  console.log('        ' + readdirSync(join(prof, 'Sessions')).join(' '), 'format', readdirSync(join(prof, 'Sessions')).filter(f => f.startsWith('Session_')).map(f => { try { return readFileSync(join(prof, 'Sessions', f)).readInt32LE(4); } catch (e) { return e.code; } }).join());
  await ui.front(); await sleep(500);
  await ui.go('feather://import', 2000);
  p = await attach(t => t.url.endsWith('/import'));
  await soon('Chrome\'s settings and tabs are found while it runs', async () => /light theme/i.test(await p.eval(text)) && /2 tabs/.test(await p.eval(text)), () => p.eval(text));
  console.log('        ' + (await p.eval(text)).replace(/\s+/g, ' '));
  await p.eval('[...document.querySelectorAll("button")].find(b=>b.textContent==="Import").click()');
  await soon('they come over', async () => /2 tabs added/.test(await p.eval(text)), () => p.eval(text), 30000);
  await sleep(500); await ui.shot('real-chrome-done');
  const s = JSON.parse(readFileSync(join(local, 'settings.json'), 'utf8'));
  check('the theme, home button and bookmarks bar are Chrome\'s', s.theme === 1 && s.homeButton && s.bookmarksBar, s);
  const z = join(local, 'Profiles/Default/zoom.json');
  console.log('        zoom: ' + (existsSync(z) ? readFileSync(z, 'utf8').replace(/\s+/g, ' ') : 'none'));
  execFileSync('taskkill', ['/PID', String(c.pid), '/T', '/F'], { stdio: 'ignore' });
};

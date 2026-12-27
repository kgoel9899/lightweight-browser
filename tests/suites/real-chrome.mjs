import { spawn, execFileSync } from 'node:child_process';
import { mkdirSync, readFileSync, rmSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { ui, check, soon, attach, sleep } from '../lib/ui.mjs';
import { chrome } from '../lib/compare.mjs';
// The import, against files that the installed Google Chrome writes itself.
const text = '((document.querySelector("main")||{}).innerText||"")';
export default async ({ local }) => {
  const dir = join(local, 'chrome'), prof = join(dir, 'Default');
  rmSync(dir, { recursive: true, force: true }); mkdirSync(prof, { recursive: true });
  writeFileSync(join(prof, 'Preferences'), JSON.stringify({ browser: { theme: { color_scheme2: 2 } } }));
  const c = spawn(chrome, ['--user-data-dir=' + dir, '--no-first-run', '--no-default-browser-check', '--remote-debugging-port=9333', '--remote-allow-origins=*', 'http://localhost:8123/a.html', 'http://localhost:8123/b.html'], { stdio: 'ignore' });
  await sleep(5000);
  // Changed on Chrome's settings page, through the calls that page makes itself.
  await fetch('http://127.0.0.1:9333/json/new?chrome://settings/appearance', { method: 'PUT' }); await sleep(3000);
  let p = await attach(t => /^chrome:\/\/settings/.test(t.url), 9333);
  const set = { 'browser.show_home_button': true, 'homepage_is_newtabpage': false, homepage: 'https://example.com/home', 'bookmark_bar.show_on_all_tabs': true, 'search.suggest_enabled': false,
    'session.restore_on_startup': 4, 'session.startup_urls': ['https://example.com/start'] };
  console.log('        ' + await p.eval(`(async()=>{const o={};for(const[k,v]of Object.entries(${JSON.stringify(set)}))o[k]=await new Promise(r=>{setTimeout(r,2000,'no answer');chrome.settingsPrivate.setPref(k,v,'',ok=>r(chrome.runtime.lastError?.message||ok))});return JSON.stringify(o)})()`));
  console.log('        dark: ' + await p.eval('matchMedia("(prefers-color-scheme: dark)").matches'));
  p = await attach(t => t.url.endsWith('/a.html') && t.type === 'page', 9333);
  p.eval('location.href="/b.html?second-page"').catch(() => {}); await ui.key('ctrl+1', 1500);
  await ui.key('ctrl+plus', 500);
  await sleep(12500);  // Chrome saves its settings every ten seconds
  for (const f of ['Preferences', 'Secure Preferences']) {
    const j = JSON.parse(readFileSync(join(prof, f), 'utf8'));
    console.log('        ' + f + ': ' + JSON.stringify({ theme: j.browser?.theme, home: j.homepage, start: j.session, dse: j.default_search_provider_data && Object.keys(j.default_search_provider_data), url: j.default_search_provider_data?.template_url_data?.url, zoom: j.partition?.per_host_zoom_levels, tuning: j.performance_tuning }));
  }
  await ui.front(); await sleep(500);
  await ui.go('feather://import', 2000);
  p = await attach(t => t.url.endsWith('/import'));
  await soon('while Chrome runs, the page asks to close it for the open tabs', async () => /Chrome is running/.test(await p.eval(text)), () => p.eval(text));
  await ui.shot('real-chrome-running');
  execFileSync('taskkill', ['/PID', String(c.pid)], { stdio: 'ignore' });  // like pressing its X
  await sleep(4000); await ui.front();
  await p.eval('[...document.querySelectorAll("button")].find(b=>b.textContent==="Check again").click()'); await sleep(1500);
  p = await attach(t => t.url.endsWith('/import'));
  await soon('once it\'s closed, they\'re found', async () => /[23] tabs/.test(await p.eval(text)), () => p.eval(text));
  await ui.shot('real-chrome');
  await p.eval('[...document.querySelectorAll("button")].find(b=>b.textContent==="Import").click()');
  await soon('everything comes over', async () => /[23] tabs added/.test(await p.eval(text)), () => p.eval(text), 30000);
  await sleep(500); await ui.shot('real-chrome-done');
  const s = JSON.parse(readFileSync(join(local, 'settings.json'), 'utf8'));
  check('home page, home button, bookmarks bar, theme and start pages are Chrome\'s', s.home === 'https://example.com/home' && s.homeButton && s.bookmarksBar && !s.suggest && s.theme === 2 && !s.restore && s.startPages[0] === 'https://example.com/start', s);
  check('so is the zoom', JSON.parse(readFileSync(join(local, 'Profiles/Default/zoom.json'), 'utf8')).localhost === 1.1);
};

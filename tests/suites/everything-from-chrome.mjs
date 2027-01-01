import { cpSync, existsSync, readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { ui, check, soon, attach, sleep } from '../lib/ui.mjs';
const text = '((document.querySelector("main")||{}).innerText||"")';
const read = f => JSON.parse(readFileSync(f, 'utf8'));
export default async ({ chrome, local, seen }) => {
  await ui.go('feather://import', 1500);
  let p = await attach(t => t.url.endsWith('/import'));
  await soon('settings and open tabs are offered', async () => /DuckDuckGo/.test(await p.eval(text)) && /2 tabs/.test(await p.eval(text)), () => p.eval(text));
  await ui.shot('import-everything');
  await p.eval('[...document.querySelectorAll("button")].find(b=>b.textContent==="Import").click()');
  await soon('the import says what it did', async () => /Settings brought over/.test(await p.eval(text)) && /2 tabs added/.test(await p.eval(text)), () => p.eval(text), 30000);
  await sleep(500); await ui.shot('import-everything-done');
  // The websites' icons came too, and the lists show them.
  const icons = `[...document.querySelectorAll(".item .ic")].map(i=>i.closest(".item").innerText.split("\\n").filter(Boolean).find(t=>!/^\\d|^.$/.test(t))+": "+(i.naturalWidth||i.textContent)).join()`;
  await ui.go('feather://history', 1500); p = await attach(t => t.url.endsWith('/history'));
  await soon('history shows a site\'s icon from Chrome, the sharper one', () => p.eval(icons).then(t => t.includes('A page from Chrome: 32')), () => p.eval(icons));
  await ui.shot('history-icons');
  await ui.go('feather://bookmarks', 1500); p = await attach(t => t.url.endsWith('/bookmarks'));
  await soon('bookmarks too', () => p.eval(icons).then(t => t.includes('Imported three: 16')), () => p.eval(icons));
  await ui.shot('bookmarks-icons');
  await ui.go('feather://extensions', 1500); p = await attach(t => t.url.endsWith('/extensions'));
  await soon('an extension without one shows its first letter', () => p.eval('[...document.querySelectorAll(".row .ic")].map(i=>i.textContent||i.naturalWidth).join()==="T"'), () => p.eval('document.querySelector("main").innerHTML'));
  const s = read(join(local, 'settings.json'));
  check('home page, search engine, theme and bookmarks bar are Chrome\'s', s.home === 'https://home.example.com/' && s.search === 'https://duckduckgo.com/?q=%s' && s.theme === 1 && s.bookmarksBar === true, s);
  check('sites that stay awake came over', s.neverSleep.includes('music.example.com'), s.neverSleep);
  check('zoom came over', read(join(local, 'Profiles/Default/zoom.json'))['zoomed.localhost'] === 1.25);
  await ui.key('ctrl+2', 2500);
  p = await attach(t => t.url.includes('from-chrome'));
  check('a tab that was open in Chrome opens when picked', !!p);
  await soon('a site keeps the permission it had', () => p.eval('navigator.permissions.query({name:"notifications"}).then(r=>r.state==="granted")'), () => p.eval('navigator.permissions.query({name:"notifications"}).then(r=>r.state)'));

  // Zoom is remembered for each site, as in Chrome.
  const ratio = () => p.eval('devicePixelRatio');
  const normal = await ratio();
  await ui.go('zoomed.localhost:8123/a.html', 2000); p = await attach(t => t.url.includes('zoomed.localhost'));
  await soon('its zoom is used', async () => Math.abs(await ratio() / normal - 1.25) < .02, ratio);
  await ui.go('localhost:8123/a.html', 2000); p = await attach(t => t.url.endsWith('localhost:8123/a.html'));
  await soon('... and only there', async () => Math.abs(await ratio() / normal - 1) < .02, ratio);

  // What an extension has saved. The engine's own copy of the helper's data stands in for Chrome's.
  const kind = 'Local Extension Settings', id = chrome.helper.id;
  await ui.extension(0); p = await attach(t => t.url.includes(id + '/popup'));
  await soon('an extension can save something', () => p.eval('chrome.storage?.local.set({kept:"from Chrome"}).then(()=>true)')); await ui.key('escape', 1500);
  const from = join(local, 'Engine/EBWebView/WV2Profile_default', kind, id);
  check('the engine keeps extension data where Chrome does', existsSync(from));
  cpSync(from, join(local, 'chrome/Default', kind, id), { recursive: true, filter: f => !f.endsWith('LOCK') });
  await ui.go('feather://profiles', 1500); p = await attach(t => t.url.endsWith('/profiles'));
  await p.eval('chrome.webview.postMessage({c:"profiles.add",name:"Second"})'); await sleep(2000);
  await ui.go('feather://import', 1500);
  p = await attach(t => t.url.endsWith('/import'));
  await soon('a second profile can import too', () => p.eval(text).then(t => t.includes('Test helper')));
  await p.eval(`document.querySelectorAll("input[type=checkbox]").forEach(b=>{if(b.checked!==b.id.includes("${id}"))b.click()});[...document.querySelectorAll("button")].find(b=>b.textContent==="Import").click()`);
  await soon('... just the extension', () => p.eval(text).then(t => t.includes('Test helper added')), () => p.eval(text), 20000);
  await ui.go('localhost:8123/b.html', 2000);
  await ui.extension(0); p = await attach(t => t.url.includes(id + '/popup'));
  await soon('the extension still has what it saved in Chrome', () => p.eval('chrome.storage?.local.get("kept").then(r=>r.kept==="from Chrome")'), () => p.eval('chrome.storage?.local.get().then(r=>JSON.stringify(r))'));
  await ui.key('escape');

  // Passwords, from the file that Chrome exports.
  const file = 'chrome-passwords.csv';
  writeFileSync(join(local, file), '\ufeffname,url,username,password,note\r\nlocalhost,http://localhost:8123/login.html,kg@example.com,"pa""ss, word",\r\nexample.com,https://example.com/,someone,secret,"two\r\nlines"\r\napp,android://abc@com.example/,x,y,\r\n');
  await ui.go('feather://passwords', 1500); p = await attach(t => t.url.endsWith('/passwords'));
  await soon('the page for passwords opens', () => p.eval('!!document.querySelector("main .bar button.main")'));
  await ui.tap(p, 'main .bar button.main'); await sleep(5000);  // Windows' own window for picking a file can be slow
  await ui.type(seen(file)); await ui.key('Return', 1500);
  await soon('passwords come from Chrome\'s export', () => p.eval(text).then(t => t.includes('2 passwords added') && t.includes('kg@example.com')), () => p.eval(text));
  await ui.shot('passwords');
  check('they aren\'t readable on the disk', !readFileSync(join(local, 'Profiles/Profile1/passwords')).includes('secret'));
  await p.eval('[...document.querySelectorAll("button")].find(b=>b.textContent==="Delete the file").click()');
  await soon('the export can be deleted from here', async () => !existsSync(join(local, file)));
  await ui.go('localhost:8123/login.html', 2000); p = await attach(t => t.url.endsWith('/login.html'));
  check('nothing is filled in by itself', await p.eval('document.getElementById("pass").value') === '');
  await ui.fillLogin(); await ui.shot('password-filled');
  await soon('the key fills in the name and password', () => p.eval('user.value==="kg@example.com"&&pass.value==="pa\\"ss, word"&&heard.join()==="user,pass"'), () => p.eval('user.value+" "+pass.value+" "+heard'));
};

import { ui, check, soon, attach, sleep } from '../lib/ui.mjs';
const title = (name, t) => soon(name, async () => (await ui.title()).startsWith(t), ui.title);
const text = async (name, page, want) => {
  const p = await attach(t => t.url.endsWith('/' + page));
  const all = () => p.eval('document.body.innerText');
  await soon(name, async () => (await all()).includes(want), async () => (await all()).slice(0, 200));
  return p;
};
const windows = (name, n) => soon(name, async () => await ui.windows() === n, ui.windows);
const pages = (name, n) => soon(name, async () => (await ui.pages()).length === n, ui.pages);
export default async () => {
  await ui.go('localhost:8123/a.html'); await title('the page opens', 'Page A'); await sleep(500);
  await ui.key('ctrl+d'); await ui.key('escape');
  await ui.key('ctrl+h'); await title('Ctrl+H opens history', 'History');
  await text('history lists the visit', 'history', 'Page A'); await ui.shot('history');
  await ui.key('ctrl+w');
  await ui.key('ctrl+shift+o'); await title('Ctrl+Shift+O opens bookmarks', 'Bookmarks');
  await text('Ctrl+D saved the page', 'bookmarks', 'Page A'); await ui.shot('bookmarks');
  await ui.key('ctrl+w');
  await ui.key('f1'); await title('F1 opens help', 'Help'); await sleep(400); await ui.shot('help'); await ui.key('ctrl+f4');
  const w = await ui.windows();
  await ui.key('ctrl+n', 1200); await windows('Ctrl+N opens a window', w + 1);
  await ui.key('ctrl+shift+w', 1000); await windows('Ctrl+Shift+W closes the window', w);
  await ui.key('ctrl+shift+n', 1500); await windows('Ctrl+Shift+N opens Incognito', w + 1); await ui.shot('incognito-start');
  await ui.go('localhost:8123/b.html'); await title('Incognito opens pages', 'Page B'); await ui.shot('incognito');
  await ui.key('ctrl+shift+w', 1000); await windows('closing Incognito keeps the first window', w);
  await ui.front();
  await ui.key('f11', 1000); await ui.shot('full-screen'); await ui.key('f11', 1000);
  await ui.key('ctrl+l'); await ui.type('localh'); await sleep(500); await ui.shot('address-bar'); await ui.key('escape'); await ui.key('escape'); await ui.key('escape');
  const n = (await ui.pages()).length;
  await ui.key('ctrl+l'); await ui.type('localhost:8123/b.html'); await ui.key('alt+return'); await pages('Alt+Enter opens the address in a new tab', n + 1);
  await title('... and shows it', 'Page B'); await sleep(500);
  await ui.key('ctrl+w'); await title('closing it goes back to the first', 'Page A');
  let p;
  await ui.key('ctrl+f', 900); await ui.type('page', 900); await ui.shot('find');
  await ui.key('ctrl+a'); await ui.key('escape');
  await ui.go('localhost:8123/b.html'); await title('shortcuts still work after finding', 'Page B');
  for (const [page, want] of [['settings', 'Settings'], ['extensions', 'Extensions'], ['memory', 'Memory'], ['import', 'Import'], ['profiles', 'Profiles'], ['clear', 'Clear']]) {
    await ui.go('feather://' + page, 300);
    if (!await title('feather://' + page + ' opens', want)) break;
    p = await attach(t => t.url.endsWith('/' + page));
    await soon('... with its content', () => p.eval('document.querySelector("main").innerText.length > 40'), undefined, 8000);
    await sleep(600); await ui.shot('page-' + page);
  }
  await ui.go('feather://help', 1500); p = await attach(t => t.url.endsWith('/help'));
  await soon('Help names the licence and credits the ad lists', () => p.eval('/MIT licence[^]*The EasyList authors \\(https:\\/\\/easylist.to\\/\\), under CC BY-SA 3.0/.test(document.querySelector("main").innerText)'));
  await p.eval('[...document.querySelectorAll("h2")].at(-1).scrollIntoView()'); await sleep(300); await ui.shot('licences');
  // The address field follows the theme at once, also while the keyboard is in the page.
  await ui.go('feather://settings', 1500); p = await attach(t => t.url.endsWith('/settings')); await ui.tap(p, 'h1');
  const [left, top] = await ui.rect(), light = async () => parseInt((await ui.pixel(left + 500, top + 62)).slice(0, 2), 16) > 128;
  await p.eval('chrome.webview.postMessage({c:"settings.set",v:{theme:2}})'); await soon('the dark theme reaches the address field', async () => !await light(), () => ui.pixel(left + 500, top + 62), 5000); await ui.shot('dark');
  await p.eval('chrome.webview.postMessage({c:"settings.set",v:{theme:1}})'); await soon('... and the light one too', light, () => ui.pixel(left + 500, top + 62), 5000);
  await p.eval('chrome.webview.postMessage({c:"settings.set",v:{theme:0}})');
};

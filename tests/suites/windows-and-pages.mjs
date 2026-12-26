import { ui, check, attach, sleep } from '../lib/ui.mjs';
const at = async t => (await ui.title()).startsWith(t);
export default async () => {
  await ui.go('localhost:8123/a.html'); await ui.key('ctrl+d'); await ui.key('escape');
  await ui.key('ctrl+h', 1800); check('Ctrl+H opens history', await at('History'), await ui.title()); await ui.shot('history');
  let p = await attach(t => t.url.endsWith('/history'));
  check('history lists the visit', (await p.eval('document.body.innerText')).includes('Page A'));
  await ui.key('ctrl+w');
  await ui.key('ctrl+shift+o', 1500); check('Ctrl+Shift+O opens bookmarks', await at('Bookmarks'), await ui.title());
  p = await attach(t => t.url.endsWith('/bookmarks')); check('Ctrl+D saved the page', (await p.eval('document.body.innerText')).includes('Page A')); await ui.shot('bookmarks');
  await ui.key('ctrl+w');
  await ui.key('f1', 1500); check('F1 opens help', await at('Help'), await ui.title()); await ui.shot('help'); await ui.key('ctrl+f4');
  const w = await ui.windows();
  await ui.key('ctrl+n', 1500); check('Ctrl+N opens a window', await ui.windows() === w + 1, await ui.windows());
  await ui.key('ctrl+shift+w', 1000); check('Ctrl+Shift+W closes the window', await ui.windows() === w, await ui.windows());
  await ui.key('ctrl+shift+n', 1800); check('Ctrl+Shift+N opens Incognito', await ui.windows() === w + 1, await ui.windows());
  await ui.go('localhost:8123/b.html', 2000); check('Incognito opens pages', await at('Page B'), await ui.title()); await ui.shot('incognito');
  await ui.key('ctrl+shift+w', 1000); check('closing Incognito keeps the first window', await ui.windows() === w, await ui.windows());
  await ui.front();
  await ui.key('f11', 1000); await ui.shot('full-screen'); await ui.key('f11', 1000);
  await ui.key('ctrl+l'); await ui.type('localh'); await sleep(500); await ui.shot('address-bar'); await ui.key('escape'); await ui.key('escape'); await ui.key('escape');
  const n = (await ui.pages()).length;
  await ui.key('ctrl+l'); await ui.type('localhost:8123/b.html'); await ui.key('alt+return', 1500); check('Alt+Enter opens the address in a new tab', (await ui.pages()).length === n + 1, await ui.pages());
  await ui.key('ctrl+w');
  await ui.key('ctrl+f', 900); await ui.type('Page'); await ui.shot('find'); await ui.key('escape'); await ui.key('escape');
  for (const page of ['settings', 'extensions', 'memory', 'import', 'profiles', 'clear']) {
    await ui.go('feather://' + page, 1800);
    const q = await attach(t => t.url.endsWith('/' + page));
    check('feather://' + page + ' opens', (await q.eval('document.querySelector("main").innerText')).length > 40);
    await ui.shot('page-' + page);
  }
};

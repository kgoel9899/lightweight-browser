import { ui, check, soon, attach, sleep, targets } from '../lib/ui.mjs';
const title = (name, t) => soon(name, async () => (await ui.title()).startsWith(t), ui.title);
const tabs = (name, n) => soon(name, async () => (await ui.pages()).length === n, ui.pages);
export default async ({ start, ended }) => {
  await ui.go('localhost:8123/a.html'); await title('the page opens', 'Page A');
  // Address bar
  await ui.go('localhost:8123/b.html'); await title('and another', 'Page B');
  await ui.key('ctrl+l'); await ui.type('localhost:8123/a', 600); await ui.shot('completion'); await ui.key('Return'); await title('the address bar finishes an address seen before', 'Page A');
  await ui.go('localhost:8123/b.html'); await title('back to the other', 'Page B');
  await ui.key('ctrl+l'); await ui.type('localh', 1500); await ui.shot('suggestions'); await ui.key('Return'); await title('also after search suggestions have come in', 'Page A');
  // Menus
  await ui.key('alt+f', 900); await ui.shot('menu'); await ui.key('escape');
  await ui.key('alt+f', 900); await ui.key('s'); await title('the menu opens Settings', 'Settings');
  await ui.key('ctrl+w'); await title('closing it returns to the page', 'Page A');
  await ui.rightClick(...await ui.tab(1)); await ui.shot('tab-menu'); await ui.key('d'); await tabs('a tab can be duplicated from its menu', 2);
  await sleep(1200); await ui.go('localhost:8123/b.html'); await title('the copy goes its own way', 'Page B');
  // Dragging a tab
  const [x1, y] = await ui.tab(2), [x2] = await ui.tab(1);
  await ui.drag(x1, y, x2 - 60, y + 2); await ui.key('ctrl+1'); await title('dragging a tab moves it', 'Page B');
  await ui.key('ctrl+2'); await title('the other one is second now', 'Page A');
  await ui.rightClick(...await ui.tab(2)); await ui.key('p'); await sleep(500); await ui.shot('pinned');
  await ui.key('ctrl+1'); await title('a pinned tab goes first', 'Page A');
  // Closing and starting again
  let p = await attach(t => /8123\/(a.html)?$/.test(t.url)); await p.eval('document.cookie = "session=kept"'); p.close();
  await sleep(16000); // the session is written every 15 seconds; this also proves that closing isn't the only time
  await ui.key('ctrl+shift+w', 500); await soon('closing the last window ends the browser', async () => ended(), undefined, 15000);
  for (let i = 0; i < 60 && await targets().then(() => true, () => false); i++) await sleep(250); // the old engine is still closing
  await sleep(1000); start();
  await soon('it starts again', async () => (await targets().catch(() => [])).some(t => t.url.includes('8123')), undefined, 30000);
  await ui.front(); await title('with the tab that was in front', 'Page A');
  check('without loading the others', (await ui.pages()).length === 1, await ui.pages());
  p = await attach(t => /8123\/(a.html)?$/.test(t.url)); check('websites remember what they knew', /session=kept/.test(await p.eval('document.cookie')), await p.eval('document.cookie')); p.close();
  await ui.key('ctrl+2'); await title('they open when picked', 'Page B');
  await attach(t => t.url.endsWith('/b.html')); await ui.shot('session');
};

// What the next start does with last time's tabs.
import { readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { ui, again, check, soon, sleep } from '../lib/ui.mjs';
const title = (name, t) => soon(name, async () => (await ui.title()).startsWith(t), ui.title);
const count = async () => (await ui.pages().catch(() => [])).length;
export default async run => {
  const file = f => join(run.local, f), read = f => JSON.parse(readFileSync(file(f), 'utf8'));
  const set = v => writeFileSync(file('settings.json'), JSON.stringify({ ...read('settings.json'), ...v }));
  const tabs = () => read('session.json').flatMap(w => w.tabs.map(t => t.url.replace(/.*\//, '')));
  await ui.key('ctrl+t'); await title('a new tab is empty', 'New tab'); await ui.go('localhost:8123/b.html'); await title('with a page in it', 'Page B');
  // As an older version would have left them: last time's tabs, then a home page and start pages that weren't used.
  set({ restore: true, home: 'http://localhost:8123/c.html', startPages: ['http://localhost:8123/c.html'] });
  await again(run); await title('the start is empty, whatever the home page is', 'New tab'); check('nothing is loaded', await count() === 0);
  check('the tabs are offered', await ui.offered()); await ui.shot('reopen-first');
  await ui.key('ctrl+t'); await title('and so is the next tab', 'New tab'); await ui.key('ctrl+w');
  // Left unanswered
  await again(run); check('left unanswered, they\'re offered again', await ui.offered());
  await ui.key('ctrl+shift+t', 1500); await title('Ctrl+Shift+T opens them too', 'Page B'); check('the popup goes', !await ui.offered());
  check('the empty tab went, and nothing was lost', tabs().join() === 'a.html,b.html', tabs());
  // Turned down
  await again(run); await ui.decline(); check('the cross closes the popup', !await ui.offered()); await title('and leaves the empty tab', 'New tab');
  await again(run); check('a no isn\'t asked about again', !await ui.offered());
  // Moving on
  await ui.go('localhost:8123/a.html'); await title('a page opens', 'Page A'); await again(run); check('the newest tabs are offered', await ui.offered());
  await ui.go('localhost:8123/b.html'); await title('going somewhere instead', 'Page B'); check('closes the popup', !await ui.offered());
  // A link from another program
  await again(run, 'http://localhost:8123/a.html'); await title('a link opens its page', 'Page A'); check('with the popup over it', await ui.offered()); await ui.shot('reopen-over-page');
  await ui.reopen(); await title('the old tab joins it', 'Page B'); check('next to the page', tabs().join() === 'a.html,b.html', tabs());
  // Without asking
  set({ reopen: true }); await again(run); await title('the setting opens them without asking', 'Page B'); check('and shows no popup', !await ui.offered());
  // The top edge of the tabs
  await ui.tabEdge(1); await title('a click on the very top of a tab picks it', 'Page A');
  await ui.maximize(); await sleep(1200); await ui.tabEdge(2); await title('also in a window that fills the screen', 'Page B'); await ui.shot('maximized');
};

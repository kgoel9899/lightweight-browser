// Needs settings that put tabs to sleep after 5 seconds; run.mjs writes them.
import { ui, check, soon, attach, sleep, targets } from '../lib/ui.mjs';
export default async () => {
  const S = 'http://localhost:8123/';
  let p = await attach(t => t.url === S + 'a.html');
  await soon('the page is scrolled down', async () => (await p.eval('scrollTo(0,700),Math.round(scrollY)')) === 700, () => p.eval('scrollY'));
  await sleep(400); p.close();
  await ui.key('ctrl+t'); await ui.go('localhost:8123/b.html'); await sleep(1000);
  await ui.shot('two-tabs');
  await ui.go('feather://memory', 1500);
  p = await attach(t => t.url.endsWith('/memory')); const asked = Date.now();
  await soon('the memory page is there', () => p.eval('!!document.querySelector("main h1")'), undefined, 30000);   // a new profile on a busy disk
  console.log('        after another ' + (Date.now() - asked) + ' ms');
  await sleep(9000); await ui.shot('tab-asleep');
  const t = await p.eval('document.querySelector("main").innerText'); console.log('        ' + t.replace(/\s+/g, ' ').slice(0, 500));
  check('a background tab goes to sleep', /asleep/i.test(t), t);
  await p.eval('[...document.querySelectorAll("button")].find(b=>/free/i.test(b.textContent)).click()'); await sleep(2500);
  check('its memory can be freed', !(await targets()).some(t => t.url === S + 'a.html'), await ui.pages()); await ui.shot('tab-freed');
  await ui.key('ctrl+1', 2500);
  await soon('it comes back when opened', async () => (await ui.title()).startsWith('Page A'), ui.title);
  p = await attach(t => t.url === S + 'a.html'); await soon('at the same place on the page', async () => Math.abs(await p.eval('scrollY') - 700) < 5, () => p.eval('scrollY'), 8000);
};

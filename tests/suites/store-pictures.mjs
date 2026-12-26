// Pictures for the Microsoft Store page. Not a test: it only makes tests/out/listing-*.png on a large screen.
import { ui, attach, sleep } from '../lib/ui.mjs';
export default async () => {
  await ui.maximize(); await sleep(1000);
  await ui.go('feather://history', 1500);   // the test page that every run starts with
  const h = await attach(t => t.url.endsWith('/history'));
  await h.eval('[...document.querySelectorAll("main button")].filter(b => /remove|delete/i.test(b.textContent + b.ariaLabel) && !/all|clear/i.test(b.textContent)).forEach(b => b.click())'); await sleep(500); h.close();
  await ui.go('https://en.wikipedia.org/wiki/Feather', 5000);
  for (const u of ['https://docs.python.org/3/', 'https://www.w3.org/', 'https://www.gutenberg.org/', 'https://www.rust-lang.org/']) { await ui.key('ctrl+t'); await ui.go(u, 5000); }
  await ui.key('ctrl+1', 2500);
  const p = await attach(t => t.url.includes('wiki/Feather'));
  await p.eval('document.querySelectorAll("#siteNotice,.cn-fundraising,#centralNotice").forEach(e=>e.remove())'); await sleep(800); p.close();
  await ui.shot('listing-1-page');
  await ui.key('ctrl+t', 1500); await ui.shot('listing-2-new-tab');
  await ui.go('feather://help', 2000); await ui.shot('listing-4-shortcuts');
  await sleep(65000);
  await ui.go('feather://memory', 3000); await ui.shot('listing-3-memory');
};

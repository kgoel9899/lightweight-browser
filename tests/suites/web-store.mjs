// Adds a well-known extension from the real Chrome Web Store with the button in the address bar. Needs the internet.
import { ui, soon, attach, sleep } from '../lib/ui.mjs';
const id = 'ddkjiahejlhfcafbddmgiahcphecmpfh', name = 'uBlock Origin Lite';
export default async () => {
  await ui.go('https://chromewebstore.google.com/detail/x/' + id, 6000);
  await soon('the store page opens', async () => /ublock/i.test(await ui.title()), ui.title, 20000); await ui.shot('store');
  await ui.addFromStore(); await sleep(1500); await ui.shot('store-adding');
  // Leaving the store's page early doesn't stop it, and the list shows it when it's there.
  await ui.go('feather://extensions', 1500);
  const p = await attach(t => t.url.endsWith('/extensions'));
  const all = () => p.eval('document.body.innerText');
  await soon('the extension was added', async () => (await all()).includes(name), async () => (await all()).slice(0, 600), 90000); await ui.shot('store-extensions');
  await ui.go('https://accounts.google.com/', 5000); await soon('Google shows its sign-in page', async () => /sign in|google/i.test(await ui.title()), ui.title, 20000); await sleep(2000); await ui.shot('google-sign-in');
};

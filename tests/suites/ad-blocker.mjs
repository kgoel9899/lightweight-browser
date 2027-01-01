import { ui, check, soon, attach, sleep } from '../lib/ui.mjs';
// A picture on the test site whose address looks like a banner's, as one of the rules has it.
const ask = (p, url = '/i.png?/ads/banners/1') => p.eval(`new Promise(r=>{const i=new Image();i.onload=()=>r("loaded");i.onerror=()=>r("blocked");i.src=${JSON.stringify(url)}+"&"+Math.random()})`);
const page = () => attach(t => t.url.endsWith('/a.html'));
const slot = p => p.eval('(()=>{const e=document.createElement("ins");e.className="adsbygoogle";e.textContent="ad";document.body.append(e);const d=getComputedStyle(e).display;e.remove();return d})()');
export default async () => {
  await soon('ads are blocked', async () => await ask(await page()) === 'blocked');
  await ui.key('f5', 1500);
  let p = await page();
  check('other requests go through', await ask(p, '/i.png?') === 'loaded');
  check('the space an ad would take is hidden', await slot(p) === 'none', await slot(p));
  await ui.shot('ad-blocker');
  await ui.shield(); await ui.shot('ad-blocker-allowed');
  await soon('the shield allows ads on this site', async () => await ask(await page()) === 'loaded');
  await soon('... and shows them', async () => await slot(await page()) !== 'none');
  await ui.go('feather://settings', 1500);
  p = await attach(t => t.url.endsWith('/settings'));
  await soon('the settings list the site', async () => await p.eval('(document.querySelector("[aria-label=\\"Sites where ads are allowed\\"]")||{}).value') === 'localhost');
  await p.eval('document.getElementById("adblock").scrollIntoView({block:"center"})'); await sleep(300); await ui.shot('ad-blocker-settings');
  await p.eval('document.getElementById("adblock").click()');
  await ui.key('ctrl+t'); await ui.go('localhost:8123/a.html'); await sleep(1500);
  check('it can be switched off', await ask(await page()) === 'loaded');
  p = await attach(t => t.url.endsWith('/settings'));
  await p.eval('chrome.webview.postMessage({c:"settings.set",v:{adsAllowed:[]}});document.getElementById("adblock").click()');
  await soon('... and on again, for every site', async () => await ask(await page()) === 'blocked');
};

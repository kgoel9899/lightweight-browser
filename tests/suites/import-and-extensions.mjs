import { readFileSync } from 'node:fs';
import { join } from 'node:path';
import { ui, check, soon, attach, sleep } from '../lib/ui.mjs';
import { targets } from '../lib/cdp.mjs';
import { makeExtension } from '../lib/fixtures.mjs';
const until = async (f, ms = 15000) => { for (const t = Date.now(); Date.now() - t < ms; await sleep(300)) { const v = await f().catch(() => null); if (v) return v; } return null; };
export default async ({ chrome, local }) => {
  await ui.go('feather://import', 1500);
  let p = await attach(t => t.url.endsWith('/import'));
  const seen = await until(() => p.eval('document.querySelector("main").innerText.includes("Test helper") && document.querySelector("main").innerText'));
  check('finds the Chrome profile and its extensions', seen && seen.includes('Test person') && seen.includes('Switched off'), await p.eval('document.querySelector("main").innerText'));
  await ui.shot('import');
  await p.eval('[...document.querySelectorAll("input[type=checkbox]")].filter(b=>!b.checked).forEach(b=>b.click()); [...document.querySelectorAll("button")].find(b=>b.textContent==="Import").click()');
  const done = await until(() => p.eval('/history|bookmarks/i.test(document.querySelector("main").innerText) && !/Importing/.test(document.querySelector("main").innerText) && document.querySelector("main").innerText'), 30000);
  await sleep(500); await ui.shot('import-done'); console.log('        ' + (await p.eval('document.querySelector("main").innerText')).replace(/\s+/g, ' ').slice(0, 400));
  check('import finishes', done);
  await ui.go('feather://bookmarks', 1200); p = await attach(t => t.url.endsWith('/bookmarks'));
  const b = await p.eval('document.body.innerText'); check('bookmarks and folders came over', ['Imported one', 'Work', 'Imported two', 'Imported three'].every(s => b.includes(s)), b);
  await ui.go('feather://history', 1200); p = await attach(t => t.url.endsWith('/history'));
  check('history came over', (await p.eval('document.body.innerText')).includes('A page from Chrome'));
  await ui.go('localhost:8123/a.html', 2000); p = await attach(t => t.url.endsWith('/a.html'));
  check('an extension runs on pages', await p.eval('document.documentElement.dataset.helper') === 'yes');
  check('an extension that was off stays off', await p.eval('document.documentElement.dataset.off') === undefined);
  check('an extension can block requests', await p.eval('fetch("/blocked.js").then(()=>"loaded",()=>"blocked")') === 'blocked');
  await ui.go('feather://extensions', 1500); p = await attach(t => t.url.endsWith('/extensions'));
  check('extensions are listed', (await p.eval('document.body.innerText')).includes('Test helper')); await ui.shot('extensions');
  await ui.key('ctrl+t'); await ui.go('localhost:8123/b.html');
  const popup = `chrome-extension://${chrome.helper.id}/popup.html`;
  await ui.extension(0);
  p = await until(() => attach(t => t.url.startsWith(popup)), 8000);
  check('a toolbar button opens the popup', p);
  if (p) { const t = await until(() => p.eval('document.getElementById("t").textContent.includes("|") && document.getElementById("t").textContent')); check('the popup sees the current page and its storage', t === 'http://localhost:8123/b.html | stored', t); await ui.shot('extension-popup'); }
  await ui.key('escape');

  // Many extensions open a page when they're added. It becomes a tab that loads when it's picked.
  const { id } = makeExtension(join(local, 'chrome/Default/Extensions'), 'Greeter', { background: { service_worker: 'bg.js' } }, { 'hello.html': '<!doctype html><title>Hello</title>',
    'bg.js': "chrome.runtime.onInstalled.addListener(()=>{chrome.tabs.create({url:'hello.html'});chrome.tabs.create({url:'http://localhost:8123/b.html?welcome'})})" });
  await ui.go('feather://import', 1500); p = await attach(t => t.url.endsWith('/import'));
  await until(() => p.eval('document.querySelector("main").innerText.includes("Greeter")'));
  await p.eval(`document.querySelectorAll("input[type=checkbox]").forEach(b=>{if(b.checked!==b.id.includes("${id}"))b.click()});[...document.querySelectorAll("button")].find(b=>b.textContent==="Import").click()`);
  const tabs = () => JSON.parse(readFileSync(join(local, 'session.json'), 'utf8')).flatMap(w => w.tabs.map(t => t.url));
  await soon('an extension\'s welcome pages become tabs', async () => [`chrome-extension://${id}/hello.html`, 'http://localhost:8123/b.html?welcome'].every(u => tabs().includes(u)), tabs, 30000);
  check('which don\'t load by themselves', !(await targets()).some(t => /hello.html|welcome/.test(t.url)), (await targets()).map(t => t.url));
  await ui.shot('welcome-tabs');
  await ui.key('ctrl+9', 2000);
  await soon('picking one opens it', async () => (await targets()).some(t => /hello.html|welcome/.test(t.url)), async () => (await targets()).map(t => t.url));
};

import { ui, attach, sleep } from '../lib/ui.mjs';
// Pictures of the ad blocker at work on the real web: a page that counts what gets through, and news sites with and without it.
export default async () => {
  const off = async v => { const p = await attach(t => t.url.endsWith('/settings')); await p.eval(`(()=>{const b=document.getElementById("adblock");if(b.checked!==${v})b.click()})()`); await sleep(2500); };
  await ui.go('feather://settings', 1500);
  for (const [on, name] of [[true, 'on'], [false, 'off']]) {
    await ui.key('ctrl+1'); await off(on); await ui.key('ctrl+t');
    for (const [site, url, wait] of [['score', 'https://adblock.turtlecute.org/', 15000], ['news', 'https://www.dailymail.co.uk/home/index.html', 14000], ['news2', 'https://www.speedtest.net/', 12000]]) {
      await ui.go(url, wait); await ui.shot(`ads-${site}-${name}`);
      const p = await attach(t => t.type === 'page' && t.url.startsWith(url.slice(0, 24))).catch(() => null);
      const n = p && await p.eval('performance.getEntriesByType("resource").length+" requests, "+Math.round(performance.getEntriesByType("resource").reduce((a,r)=>a+r.transferSize,0)/1024)+" KB seen; "+document.body.innerText.replace(/\\s+/g," ").slice(0,' + (site === 'score' ? 9000 : 300) + ')').catch(e => e.message);
      console.log(`        ${site}, blocker ${name}: ${n}`);
    }
    await ui.key('ctrl+w');
  }
};

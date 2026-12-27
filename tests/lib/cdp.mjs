// Small DevTools client for driving the test build (Node 22+).
export const sleep = ms => new Promise(r => setTimeout(r, ms));
export async function targets(port = 9222) { return (await fetch(`http://127.0.0.1:${port}/json`)).json(); }
export async function attach(match, port = 9222) {
  let t;
  for (let i = 0; i < 40 && !t; i++) { t = (await targets(port).catch(() => [])).find(x => match(x)); if (!t) await sleep(250); }
  if (!t) throw new Error('no such page');
  const ws = new WebSocket(t.webSocketDebuggerUrl);
  await new Promise((r, j) => { ws.onopen = r; ws.onerror = j; });
  let id = 0; const wait = new Map();
  ws.onmessage = e => { const m = JSON.parse(e.data); if (wait.has(m.id)) { wait.get(m.id)(m); wait.delete(m.id); } };
  const send = (method, params = {}) => new Promise((r, j) => { wait.set(++id, r); setTimeout(() => j(new Error(method + ' got no answer')), 30000).unref(); ws.send(JSON.stringify({ id, method, params })); });
  return {
    target: t, send, close: () => ws.close(),
    async eval(expression) { const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true, userGesture: true }); if (r.result?.exceptionDetails) throw new Error(JSON.stringify(r.result.exceptionDetails.exception?.description || r.result.exceptionDetails)); return r.result?.result?.value; },
    async shot(file) { const r = await send('Page.captureScreenshot', { format: 'png' }); if (!r.result) throw new Error(JSON.stringify(r)); (await import('node:fs')).writeFileSync(file, Buffer.from(r.result.data, 'base64')); },
  };
}

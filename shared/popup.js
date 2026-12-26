// Only ever put into an extension's pop-up, before its own scripts run.
(() => {
  if (location.protocol !== 'chrome-extension:' || window !== top || !window.chrome) return;
  const page = __PAGE__, options = __OPTIONS__, c = chrome;
  // Each web view counts as a tab of its own to an extension, so a pop-up that asks for "the current tab"
  // would get itself. Answer with the page the person is looking at.
  if (c.tabs && c.tabs.query) {
    const query = c.tabs.query.bind(c.tabs);
    const mine = t => (t.url || t.pendingUrl || '').startsWith(location.origin);
    const current = async () => {
      let own = null;
      try { own = await c.tabs.getCurrent(); } catch (e) {}
      const all = (await query({})).filter(t => !mine(t) && (!own || t.id !== own.id));
      const same = all.filter(t => t.url === page);
      const l = (same.length ? same : all).sort((a, b) => (b.lastAccessed || 0) - (a.lastAccessed || 0));
      return l.length ? [Object.assign({}, l[0], { active: true, highlighted: true })] : [];
    };
    c.tabs.query = (q, done) => {
      const p = q && (q.active || q.highlighted) ? current() : query(q || {}).then(l => l.filter(t => !mine(t)));
      if (typeof done !== 'function') return p;
      p.then(done, () => done([]));
    };
  }
  if (c.runtime && options) c.runtime.openOptionsPage = done => { open(c.runtime.getURL(options)); if (done) done(); return Promise.resolve(); };
  // The window takes the size of what's in it, as in Chrome.
  let last = '';
  const size = () => {
    const b = document.body, d = document.documentElement;
    if (!b) return;
    const r = b.getBoundingClientRect(), h = d.getBoundingClientRect(), s = getComputedStyle(b);
    const wide = Math.ceil(Math.max(r.width + parseFloat(s.marginLeft) + parseFloat(s.marginRight), b.scrollWidth));
    const high = Math.ceil(Math.max(r.height + parseFloat(s.marginTop) + parseFloat(s.marginBottom), b.scrollHeight, h.height));
    const k = wide + 'x' + high;
    if (k !== last) { last = k; c.webview.postMessage({ popupSize: [wide, high] }); }
  };
  const go = () => {
    // Let the page choose its own width instead of filling the window.
    const st = document.createElement('style');
    st.textContent = ':where(html){width:max-content;min-width:25px;max-width:800px}';
    (document.head || document.documentElement).prepend(st);
    size();
    new ResizeObserver(size).observe(document.body);
    new MutationObserver(size).observe(document.body, { childList: true, subtree: true, attributes: true });
    setTimeout(size, 60);
    setTimeout(size, 300);
  };
  document.readyState === 'loading' ? addEventListener('DOMContentLoaded', go) : go();
})();

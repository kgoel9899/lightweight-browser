// Fills in a saved name and password, when the person has asked for it. Runs in the page once and leaves nothing behind.
(origin, name, password) => {
  if (location.origin !== origin) return false;  // the page has gone elsewhere meanwhile
  const seen = e => !e.disabled && !e.readOnly && e.getClientRects().length && getComputedStyle(e).visibility !== 'hidden';
  const boxes = [];
  const walk = root => {
    for (const e of root.querySelectorAll('*')) {
      if (e.shadowRoot) walk(e.shadowRoot);
      if (e instanceof HTMLInputElement && seen(e)) boxes.push(e);
    }
  };
  walk(document);
  const put = (e, v) => {
    Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value').set.call(e, v);
    for (const n of ['input', 'change']) e.dispatchEvent(new Event(n, { bubbles: true, composed: true }));
  };
  const about = e => (e.name + ' ' + e.id + ' ' + e.autocomplete + ' ' + e.placeholder).toLowerCase();
  const text = e => ['text', 'email', 'tel', 'url'].includes(e.type);
  const pass = boxes.find(e => e.type === 'password' && e.autocomplete !== 'new-password');
  // The name goes in the box before the password, or, where that comes on a later page, in the one that asks for a name.
  const user = pass ? boxes.slice(0, boxes.indexOf(pass)).filter(e => text(e) && e.form === pass.form).pop()
    : boxes.find(e => text(e) && (e.type === 'email' || /user|e-?mail|login|account|identifier/.test(about(e))));
  if (user && name) put(user, name);
  if (pass) put(pass, password);
  (pass || user)?.focus();
  return !!(pass || user);
}

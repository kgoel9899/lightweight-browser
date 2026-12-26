// Test data made on the spot: a Chrome profile with bookmarks, history and two extensions.
import { mkdirSync, writeFileSync } from 'node:fs';
import { createHash, generateKeyPairSync } from 'node:crypto';
import { join } from 'node:path';

const put = (f, v) => writeFileSync(f, typeof v === 'string' || Buffer.isBuffer(v) ? v : JSON.stringify(v));
export function makeExtension(root, name, manifest, files) {
  const key = generateKeyPairSync('rsa', { modulusLength: 2048 }).publicKey.export({ type: 'spki', format: 'der' });
  const id = [...createHash('sha256').update(key).digest('hex').slice(0, 32)].map(c => 'abcdefghijklmnop'[parseInt(c, 16)]).join('');
  const dir = join(root, id, '1.2.0_0');
  mkdirSync(dir, { recursive: true });
  put(join(dir, 'manifest.json'), { manifest_version: 3, name, version: '1.2.0', key: key.toString('base64'), ...manifest });
  for (const [f, v] of Object.entries(files)) put(join(dir, f), v);
  return { id, dir };
}

export async function makeChrome(dir) {
  const prof = join(dir, 'Default');
  mkdirSync(prof, { recursive: true });
  put(join(dir, 'Local State'), { profile: { info_cache: { Default: { name: 'Test person', user_name: '' } } } });
  const url = (id, name, url) => ({ id: String(id), name, type: 'url', url, date_added: '13370000000000000' });
  const folder = (id, name, children) => ({ id: String(id), name, type: 'folder', children });
  put(join(prof, 'Bookmarks'), { version: 1, roots: {
    bookmark_bar: folder(1, 'Bookmarks bar', [url(4, 'Imported one', 'http://localhost:8123/a.html'), folder(5, 'Work', [url(6, 'Imported two', 'http://localhost:8123/b.html')])]),
    other: folder(2, 'Other bookmarks', [url(7, 'Imported three', 'https://example.com/')]), synced: folder(3, 'Mobile bookmarks', []) } });
  try {
    const { DatabaseSync } = await import('node:sqlite');
    const db = new DatabaseSync(join(prof, 'History'));
    db.exec('CREATE TABLE urls(id INTEGER PRIMARY KEY,url LONGVARCHAR,title LONGVARCHAR,visit_count INTEGER DEFAULT 0 NOT NULL,typed_count INTEGER DEFAULT 0 NOT NULL,last_visit_time INTEGER NOT NULL,hidden INTEGER DEFAULT 0 NOT NULL)');
    const add = db.prepare('INSERT INTO urls(url,title,visit_count,typed_count,last_visit_time) VALUES(?,?,?,?,?)');
    const now = (BigInt(Date.now()) + 11644473600000n) * 1000n;
    add.run('https://example.org/from-chrome', 'A page from Chrome', 5, 2, now - 3600000000n);
    db.close();
  } catch (e) { console.log('no sqlite in this Node: ' + e.message); }
  const root = join(prof, 'Extensions');
  const helper = makeExtension(root, 'Test helper', {
    action: { default_popup: 'popup.html', default_title: 'Test helper' }, permissions: ['tabs', 'storage', 'declarativeNetRequest'], host_permissions: ['<all_urls>'],
    background: { service_worker: 'bg.js' }, content_scripts: [{ matches: ['http://localhost/*'], js: ['content.js'] }],
    declarative_net_request: { rule_resources: [{ id: 'r', enabled: true, path: 'rules.json' }] },
  }, {
    'popup.html': '<!doctype html><body style="width:260px;font:14px sans-serif"><h3>Test helper</h3><p id=t>...</p><script src=popup.js></script>',
    'popup.js': "chrome.tabs.query({active:true,currentWindow:true}).then(async([t])=>{document.getElementById('t').textContent=(t&&t.url)+' | '+(await chrome.storage.local.get('n')).n})",
    'bg.js': "chrome.runtime.onInstalled.addListener(()=>chrome.storage.local.set({n:'stored'}))",
    'content.js': "document.documentElement.dataset.helper='yes'",
    'rules.json': [{ id: 1, priority: 1, action: { type: 'block' }, condition: { urlFilter: 'blocked.js' } }],
  });
  const off = makeExtension(root, 'Switched off', { content_scripts: [{ matches: ['http://localhost/*'], js: ['c.js'] }] }, { 'c.js': "document.documentElement.dataset.off='yes'" });
  put(join(prof, 'Preferences'), {});
  put(join(prof, 'Secure Preferences'), { extensions: { settings: { [helper.id]: { location: 1, state: 1, path: helper.id + '/1.2.0_0' }, [off.id]: { location: 1, disable_reasons: [1], path: off.id + '/1.2.0_0' } } } });
  return { helper, off };
}

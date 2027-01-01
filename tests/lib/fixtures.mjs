// Test data made on the spot: a Chrome profile with bookmarks, history and two extensions.
import { mkdirSync, writeFileSync } from 'node:fs';
import { createHash, generateKeyPairSync } from 'node:crypto';
import { crc32, deflateSync } from 'node:zlib';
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

// Chrome's file of open tabs: "SNSS", a version, then changes, each a size, a kind and its data.
export function session(tabs) {
  const int = n => { const b = Buffer.alloc(4); b.writeInt32LE(n); return b; };
  const pad = b => Buffer.concat([b, Buffer.alloc(-b.length & 3)]);
  const change = (kind, ...data) => { const d = Buffer.concat(data), h = Buffer.alloc(3); h.writeUInt16LE(d.length + 1); h[2] = kind; return Buffer.concat([h, d]); };
  const page = (tab, i, url, title) => { const d = Buffer.concat([int(tab), int(i), int(url.length), pad(Buffer.from(url)), int(title.length), pad(Buffer.from(title, 'utf16le'))]); return change(6, int(d.length), d); };
  return Buffer.concat([Buffer.from('SNSS'), int(3), ...tabs.flatMap(([url, title], i) => [change(0, int(1), int(10 + i)), change(2, int(10 + i), int(i)),
    page(10 + i, 0, 'https://example.com/before', 'Before'), page(10 + i, 1, url, title), change(7, int(10 + i), int(1))]),
    change(0, int(1), int(99)), page(99, 0, 'https://example.com/closed', 'Closed'), change(16, int(99), int(0), int(0), int(0))]);
}

// A square picture in one colour.
export function png(size, rgb) {
  const part = (kind, d) => { const b = Buffer.alloc(12 + d.length); b.writeUInt32BE(d.length); b.write(kind, 4); d.copy(b, 8); b.writeUInt32BE(crc32(b.subarray(4, 8 + d.length)), 8 + d.length); return b; };
  const head = Buffer.from([0, 0, 0, size, 0, 0, 0, size, 8, 2, 0, 0, 0]), line = Buffer.from([0, ...Array(size).fill(rgb).flat()]);
  return Buffer.concat([Buffer.from('\x89PNG\r\n\x1a\n', 'latin1'), part('IHDR', head), part('IDAT', deflateSync(Buffer.concat(Array(size).fill(line)))), part('IEND', Buffer.alloc(0))]);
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
    const fav = new DatabaseSync(join(prof, 'Favicons'));
    fav.exec('CREATE TABLE icon_mapping(id INTEGER PRIMARY KEY,page_url LONGVARCHAR NOT NULL,icon_id INTEGER);CREATE TABLE favicon_bitmaps(id INTEGER PRIMARY KEY,icon_id INTEGER NOT NULL,last_updated INTEGER DEFAULT 0,image_data BLOB,width INTEGER DEFAULT 0,height INTEGER DEFAULT 0,last_requested INTEGER DEFAULT 0)');
    const icon = (n, page, ...sizes) => { fav.prepare('INSERT INTO icon_mapping(page_url,icon_id) VALUES(?,?)').run(page, n); for (const [w, rgb] of sizes) fav.prepare('INSERT INTO favicon_bitmaps(icon_id,image_data,width,height) VALUES(?,?,?,?)').run(n, png(w, rgb), w, w); };
    icon(1, 'https://example.org/from-chrome', [16, [200, 0, 0]], [32, [0, 160, 70]]);
    icon(2, 'https://example.com/', [16, [40, 90, 220]]);
    fav.close();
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
  put(join(prof, 'Preferences'), {
    bookmark_bar: { show_on_all_tabs: true }, browser: { theme: { color_scheme: 1 } }, credentials_enable_service: true,
    performance_tuning: { tab_discarding: { exceptions_with_time: { 'music.example.com': '1' } } },
    partition: { per_host_zoom_levels: { x: { 'zoomed.localhost': { last_modified: '1', zoom_level: 1.2239010857415449 } } } },
    profile: { content_settings: { exceptions: { geolocation: { 'http://localhost:8123,http://localhost:8123': { setting: 1 }, 'https://[*.]example.com,*': { setting: 1 } }, notifications: { 'http://localhost:8123,*': { setting: 1 }, 'https://news.example.com:443,*': { setting: 2 } } } } },
  });
  mkdirSync(join(prof, 'Sessions'));
  put(join(prof, 'Sessions', 'Session_13370000000000000'), session([['http://localhost:8123/b.html?from-chrome', 'Open in Chrome'], ['https://example.com/second', 'Second one']]));
  put(join(prof, 'Secure Preferences'), { homepage: 'https://home.example.com/', homepage_is_newtabpage: false,
    default_search_provider_data: { template_url_data: { short_name: 'DuckDuckGo', keyword: 'duckduckgo.com', url: 'https://duckduckgo.com/?q={searchTerms}' } }, extensions: { settings: { [helper.id]: { location: 1, state: 1, path: helper.id + '/1.2.0_0' }, [off.id]: { location: 1, disable_reasons: [1], path: off.id + '/1.2.0_0' } } } });
  return { helper, off };
}

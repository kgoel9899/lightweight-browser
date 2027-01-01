# How Feather is built

Both versions have the same design and share the browser's own pages (`shared/pages.html`), the script for
extension pop-ups (`shared/popup.js`), the installer and the tests.

## The engine

Pages are shown by **Microsoft Edge WebView2**, the Chromium engine that Windows 11 and up-to-date Windows 10
already have. Compared with putting a copy of Chromium in the app (CEF, Electron):

- nothing to download: the program is about 2 MB instead of 150 to 200 MB;
- Windows keeps it up to date, so security fixes arrive without a new version of Feather;
- video and audio formats such as H.264 and AAC work, which free Chromium builds leave out;
- the engine's files are shared in memory with other programs that use it.

The price is that some of Chrome's own services aren't there. They are listed in the README.

## What Feather does itself

The window, tabs, toolbar, address bar, menus, find bar and new tab page are plain Win32: GDI for text, GDI+ for
smooth shapes, no framework. An empty tab is a drawing, not a web page, so it needs no engine process.

| Part | C++ (`cpp/src`) | Rust (`rust/src`) |
|---|---|---|
| start-up, profiles, saved session | `app.cpp` | `main.rs`, `app.rs` |
| loading the engine | `wv2.cpp` | `engine.rs` |
| the window and drawing | `window.cpp`, `gfx.cpp` | `window.rs`, `paint.rs`, `gfx.rs` |
| tabs and page events | `tabs.cpp` | `tabs.rs` |
| memory saver | `tabs.cpp` | `memory.rs` |
| shortcuts | `tabs.cpp` | `keys.rs` |
| address bar, find bar, menus | `omnibox.cpp`, `find.cpp`, `menus.cpp` | `omnibox.rs`, `find.rs`, `menus.rs` |
| extensions, `.crx` packages | `extensions.cpp`, `crx.cpp` | `extensions.rs`, `crx.rs` |
| ad blocker | `adblock.cpp` | `adblock.rs` |
| import from Chrome | `import.cpp` | `import.rs` |
| passwords from Chrome | `passwords.cpp` | `passwords.rs` |
| last time's tabs, and the popup that offers them | `last.cpp` | `last.rs` |
| cookies that end with a session | `cookies.cpp` | `cookies.rs` |
| settings, history, bookmarks | `store.cpp`, `json.cpp` | `store.rs` |
| the browser's own pages | `pages.cpp` | `pages.rs` |

## How it saves memory

1. **Empty tabs are free.** The new tab page is drawn by the window itself.
2. **One process per site** (`--process-per-site`) instead of one per tab, and no spare process kept waiting.
   Different sites still never share a process: Chromium's site isolation stays on.
3. **Sleep.** A tab that has been in the background for a minute is frozen (`TrySuspend`). It uses no processor
   time, and Windows can take back most of its memory. It wakes the moment it's picked.
4. **Free.** After 15 minutes, or sooner when Feather as a whole is above its budget (a fifth of the PC's memory,
   between 700 MB and 2 GB), the page is closed and the tab stays. Picking it loads the page again at the same
   place, with its back list.
5. **Left alone:** the tab in front, tabs that play sound, use the camera or microphone, are loading or have
   something typed into them, and sites on the "always keep awake" list. Incognito tabs sleep but are never closed.
6. **Lazy start.** Feather starts with an empty tab, which needs no engine memory. Last time's tabs come back
   only when you ask for them, and then only the one in front loads.

The delays and the budget can be changed in Settings.

## How it blocks ads

`tools/adblock.py` turns EasyList and EasyPrivacy into about 12,000 rules in Chromium's own format
(`declarativeNetRequest`) and merges their 62,000 plain domains into a few of them. Feather hands these to the engine
once, as a built-in extension without any script. The engine then checks each request itself, so nothing runs in the
pages and no request waits for Feather. Allowing ads on a site adds one more rule. The lists are as new as the version of
Feather; run the tool again to refresh them.

## Rules that keep it stable and safe

- Everything with a window or a page lives on one thread. Slow work (network, files, unpacking) runs on others and
  posts its result back.
- A page is never closed inside one of the engine's own events; that's posted and done from the message loop. The
  engine crashes otherwise.
- `feather://settings` and the other own pages are answered from inside the program under
  `https://feather.internal/`, in an engine profile of their own, where no extension is ever installed. Websites
  can't open them, and only they can send the browser orders.
- `.crx` files are checked before anything is unpacked: every signature must be valid, one must come from the
  extension's own key, and no file may land outside the extension's folder.
- Passwords from Chrome's export are encrypted with the Windows account and read back only when the person presses the key in
  the address bar. They go to the site they were saved for and nowhere else, and are never filled in by themselves.
- In Rust, shared state is in `Cell` and `RefCell`, borrowed only for a moment and never across a call into Windows
  or the engine, because both can call straight back.

## Where things are kept

`%LOCALAPPDATA%\Feather` (Rust: `%LOCALAPPDATA%\Feather Rust`): `settings.json`, `profiles.json`, `session.json`, `last-session.json`,
`feather.log` (errors only, no addresses), one folder per profile under `Profiles`, and the engine's own data under
`Engine`. The Store package keeps the same files in its own folder, `%LOCALAPPDATA%\Packages\<name>\LocalState`.
Passwords and cookies are in the engine's data, encrypted by Windows for the signed-in user. Passwords brought over from
Chrome are in `Profiles\<profile>\passwords`, encrypted in the same way.

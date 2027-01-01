# Testing

Every push builds both versions and tests them on a real Windows machine (GitHub Actions, `windows-latest`). The
tests press real keys and click with a real pointer, then check the window and, through the DevTools protocol, the
page. Screenshots and figures from the newest run are on the
[`test-images` branch](https://github.com/kgoel9899/lightweight-browser/tree/test-images/images).

| Suite | What it checks |
|---|---|
| `shortcuts` | new, close, reopen and switch tabs, typing an address, links, back and forward, reload, zoom |
| `windows-and-pages` | history, bookmarks, help, new and incognito windows, full screen, find, every own page |
| `menus-and-session` | address completion, menus by keyboard, dragging and pinning tabs, tabs coming back after a restart |
| `starting-again` | the empty start, the popup that offers last time's tabs, and what answers it |
| `import-and-extensions` | bookmarks, history and extensions from a made-up Chrome profile; running, opening and removing an extension |
| `everything-from-chrome` | settings, permissions, zoom, open tabs, extension data and passwords from Chrome |
| `ad-blocker` | what's blocked, what isn't, and the switch for each site |
| `web-store` | adding uBlock Origin Lite from the real Chrome Web Store with the button in the address bar |
| `memory-saver` | a background tab sleeps, is freed, and comes back at the same place |
| `installer.ps1` | installs without administrator rights, shows in Start and Apps, opens, closes, uninstalls completely |
| `store.ps1` | the Microsoft Store package: installs, opens from Start, passes the suites above, uninstalls completely |
| `store-check.ps1` | Microsoft's App Certification Kit on that package |
| `compare-memory.mjs` | the same pages in Feather and in Chrome: see [PERFORMANCE](PERFORMANCE.md) |
| `compare-speed.mjs` | start-up time and a small page benchmark in both |
| `compare-saver.mjs` | Feather against Chrome's Memory Saver on Maximum, and against Brave |
| `real-chrome` | the import, from the files that the installed Chrome writes while it runs |
| `real-extensions` | the import with a dozen extensions from the real Chrome Web Store |
| `real-sites` | pictures of real sites with the ad blocker on and off |
| `real-demo` | not a test: records the clip on the front page, which `tools/clip.py` then makes into a GIF |
| `cargo test` | addresses, history, bookmarks, settings, imports, extension packages |

The comparisons and the `real-` suites run only when you start the workflow by hand (*Actions > Build and test on
Windows > Run workflow*), because they take longer than everything else together. Their results are on the
[`compare-images` branch](https://github.com/kgoel9899/lightweight-browser/tree/compare-images/images).

## Run them yourself

On Windows, with Node 22 or newer and nothing else needing the keyboard for a few minutes:

```powershell
node tests/run.mjs shortcuts
$env:FEATHER = "rust\build\FeatherRust.exe"; $env:FEATHER_CLASS = "FeatherRustWindow"
node tests/run.mjs shortcuts windows-and-pages
node tests/compare-memory.mjs rust\build\FeatherRust.exe
```

They use a data folder of their own and never touch your Feather or Chrome profile. Screenshots go to `tests/out`.

## Not covered by tests

- Signing in with a real Google account, and the engine's own saving of passwords: that needs an account.
- Printing, camera and microphone, Windows 10, several screens with different scaling.

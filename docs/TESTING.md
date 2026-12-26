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
| `import-and-extensions` | bookmarks, history and extensions from a made-up Chrome profile; running, opening and removing an extension |
| `memory-saver` | a background tab sleeps, is freed, and comes back at the same place |
| `installer.ps1` | installs without administrator rights, shows in Start and Apps, opens, closes, uninstalls completely |
| `compare-memory.mjs` | the same pages in Feather and in Chrome: see [PERFORMANCE](PERFORMANCE.md) |
| `compare-speed.mjs` | start-up time and a small page benchmark in both |
| `cargo test` | addresses, history, bookmarks, settings, extension packages |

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

- Signing in with a real Google account, and saving passwords: that needs an account.
- Installing from the Chrome Web Store: extensions from a folder, a `.crx` file and a Chrome profile are tested.
- Printing, camera and microphone, Windows 10, several screens with different scaling.

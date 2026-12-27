# Feather

A small, fast web browser for Windows that works like Chrome and uses much less memory once tabs sit in the
background. It comes in two versions that do the same: one in C++ and one in Rust.

![New tab page](docs/images/new-tab.png)

Feather draws its own window, tabs, address bar and new tab page in plain Win32 code. Web pages are shown by
Microsoft Edge WebView2, the Chromium engine that Windows already has and keeps up to date. So pages behave as they do
in Chrome, and the whole installer is about 1.4 MB.

## Memory

Task Manager's figure for ten real sites, on the same Windows PC ([how it was measured](docs/PERFORMANCE.md)):

| | Feather | Chrome |
|---|---|---|
| One empty tab | 2 MB | 180 to 195 MB |
| Ten tabs, just opened | 1.2 to 1.4 GB | 1.3 to 1.8 GB |
| Ten tabs, three minutes later | **174 to 264 MB** | 833 to 1,523 MB |

With Chrome's Memory Saver on its strongest setting, Chrome was at 879 to 1,111 MB after three minutes. Brave was at
595 MB, and at 958 MB just after opening, which is less than Feather, because it blocks ads.

The big difference comes from putting background tabs to sleep. A tab you're looking at costs about the same in both, and the two
start and run pages at about the same speed.

## What it does

- Tabs that you can drag, pin, mute and pull out into a window, and that come back after a restart
- [Chrome's shortcuts](docs/SHORTCUTS.md), and an address bar with suggestions and completion
- Extensions: import the ones you have in Chrome, or press **Add to Feather** on a Chrome Web Store page
- Import from Chrome: bookmarks, history, settings, site permissions, zoom, open tabs, extensions with what they've saved,
  and passwords through Chrome's own export file
- Profiles, incognito windows, bookmarks, history, downloads, find, print, zoom, full screen, developer tools
- Saved passwords and signing in to websites
- An ad and tracker blocker, with a shield in the address bar to switch it off for one site
- A memory saver you can tune, with a list of sites that stay awake

| | |
|---|---|
| ![Importing from Chrome](docs/images/import-from-chrome.png) | ![Passwords from Chrome](docs/images/passwords.png) |
| ![The key that fills in a password](docs/images/password-key.png) | ![An extension from the Chrome Web Store](docs/images/chrome-web-store.png) |
| ![Incognito](docs/images/incognito.png) | ![Find in the page](docs/images/find.png) |

## What it can't do

- **Sync with a Google account.** Google keeps that for Chrome. Websites, Google's included, keep you signed in, but
  Google sometimes refuses sign-in in browsers built on another company's engine.
- **Bring over Chrome's cookies, sign-ins and cards.** Chrome locks them to itself, so you sign in to each site once more.
  Saved addresses, themes, tab groups and search shortcuts stay behind too.
- Block ads in incognito windows: the engine runs no extensions there.
- Notifications from websites that are closed, page translation, and casting to a TV.
- Extensions in the old format (Manifest V2), which Chrome has dropped too, and starting an extension that has no
  pop-up from its toolbar button.
- Run on anything but Windows 10 and 11 (64-bit). For phones there's a [separate Android app](android/README.md).

## Get it

Open the newest green run under [Actions](https://github.com/kgoel9899/lightweight-browser/actions) and download
`feather-cpp` or `feather-rust` under Artifacts. The installer isn't signed yet, so Windows warns about it:
[how to give Feather to friends](docs/SHARING.md) explains what to click and how to get rid of the warning.

The two versions can be installed side by side. Each keeps its own data.

## Build it

On Linux, WSL or a GitHub Actions machine:

```sh
sudo apt install g++-mingw-w64-x86-64-posix libz-mingw-w64-dev nsis make
make -C cpp installer      # cpp/build/Feather.exe and Feather-Setup-1.0.0.exe
make -C rust installer     # rust/build/FeatherRust.exe and FeatherRust-Setup-1.0.0.exe; needs rustup
```

## More

[How it's built](docs/ARCHITECTURE.md) · [Performance](docs/PERFORMANCE.md) · [Testing](docs/TESTING.md) ·
[Shortcuts](docs/SHORTCUTS.md) · [Sharing](docs/SHARING.md) · [Microsoft Store](docs/STORE.md) ·
[Privacy](docs/PRIVACY.md) · [Contributing](CONTRIBUTING.md) ·
[Security](SECURITY.md)

No licence has been chosen yet, so the code is all rights reserved for now. Parts by others are listed in
[third-party notices](third_party/THIRD-PARTY-NOTICES.txt).

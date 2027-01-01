# Feather

A small, fast web browser for Windows that works like Chrome and uses much less memory once tabs sit in the
background. It comes in two versions that do the same: one in C++ and one in Rust.

Built with [Claude](https://claude.com).

![Feather in use: typing an address, tabs, finding text, importing from Chrome, and the memory page](docs/images/feather.gif)

Feather draws its own window, tabs, address bar and new tab page in plain Win32 code. Web pages are shown by
Microsoft Edge WebView2, the Chromium engine that Windows already has and keeps up to date. So pages behave as they do
in Chrome, and the whole installer is about 1.4 MB.

## Memory

Task Manager's figure for ten real sites, on the same Windows PC ([how it was measured](docs/PERFORMANCE.md)):

| | Feather | Brave | Chrome, Memory Saver on Maximum |
|---|---|---|---|
| Ten tabs, just opened | **640 to 651 MB** | 958 to 1,121 MB | 1,327 to 1,366 MB |
| Ten tabs, three minutes later | **81 to 86 MB** | 595 to 681 MB | 879 to 1,111 MB |

An empty tab takes 2 MB, because it's a drawing and not a web page. Two things make the big difference: ads and trackers are
blocked, and tabs in the background go to sleep. With ads allowed, ten tabs that were just opened cost as much as in Chrome.

![The same page with the ad blocker off and on](docs/images/ad-blocker.png)

## What it does

- Tabs that you can drag, pin, mute and pull out into a window. Feather starts empty and offers to reopen last time's tabs
- [Chrome's shortcuts](docs/SHORTCUTS.md), and an address bar with suggestions and completion
- Extensions: import the ones you have in Chrome, or press **Add to Feather** on a Chrome Web Store page
- Import from Chrome: bookmarks, history, settings, site permissions, zoom, open tabs, extensions with what they've saved, websites' icons,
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
| ![New tab page](docs/images/new-tab.png) | ![The memory page, in the dark theme](docs/images/memory.png) |

And [on Android](android/README.md):

![Feather for Android: new tab page, a website, and the tab list](docs/images/android/overview.png)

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

| | Download | For |
|---|---|---|
| **Feather** | [Feather-Setup-1.0.2.exe](https://github.com/kgoel9899/lightweight-browser/raw/main/downloads/Feather-Setup-1.0.2.exe) | Windows 10 and 11, 64-bit. Pick this one if you're not sure. |
| Feather Rust | [FeatherRust-Setup-1.0.2.exe](https://github.com/kgoel9899/lightweight-browser/raw/main/downloads/FeatherRust-Setup-1.0.2.exe) | The same browser, written in Rust |
| Feather for Android | [Feather-1.0.0.apk](https://github.com/kgoel9899/lightweight-browser/raw/main/android/release/Feather-1.0.0.apk) | Android 9 and newer ([how to install it](android/INSTALL.md)) |

**The installer isn't signed, so Windows says "Windows protected your PC".** Click **More info**, then **Run anyway**. The
warning means that Microsoft doesn't know who made the file, not that it found something bad. You can check it yourself: all
the source is here, Feather has no account, ads or analytics, and [the download page](downloads/README.md) lists what it does
send, such as address bar suggestions, and each file's SHA-256.

The two Windows versions can be installed side by side. Each keeps its own data.

## Build it

On Linux, WSL or a GitHub Actions machine:

```sh
sudo apt install g++-mingw-w64-x86-64-posix libz-mingw-w64-dev nsis make
make -C cpp installer      # cpp/build/Feather.exe and Feather-Setup-1.0.2.exe
make -C rust installer     # rust/build/FeatherRust.exe and FeatherRust-Setup-1.0.2.exe; needs rustup
```

## More

[How it's built](docs/ARCHITECTURE.md) · [Performance](docs/PERFORMANCE.md) · [Testing](docs/TESTING.md) ·
[Shortcuts](docs/SHORTCUTS.md) · [Sharing](docs/SHARING.md) · [Microsoft Store](docs/STORE.md) ·
[Privacy](docs/PRIVACY.md) · [Contributing](CONTRIBUTING.md) ·
[Security](SECURITY.md)

## Licence

Feather's own code is under the [MIT licence](LICENSE). The parts by others that are built in keep their own licences, and
MIT doesn't cover them. The ad blocker's rules (`shared/adblock.zip`) are made from EasyList and EasyPrivacy by
[The EasyList authors](https://easylist.to/) and stay under
[CC BY-SA 3.0](https://creativecommons.org/licenses/by-sa/3.0/). The rest is in the
[third-party notices](third_party/THIRD-PARTY-NOTICES.txt), which are installed with the app.

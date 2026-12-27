# Feather for Android

The same idea as Feather for Windows, for a phone: a small browser that gives memory back as soon as a tab doesn't need
it. It needs Android 9 or newer, and the whole app is about 130 KB.

![New tab page, a website, and the tab list](../docs/images/android/overview.png)

- [Put it on your phone, and give it to friends](INSTALL.md)
- [What was tested, and how much memory it uses](TESTING.md)

With ten websites open for a while it used less than half of what Chrome did on the same emulator: 420 to 441 MB
against 1,023 to 1,040 MB. [How that was measured](TESTING.md#memory), and what it doesn't show.

- Tabs that come back after a restart, incognito tabs, and a list that shows which tabs use memory
- One bar for addresses and searches, with suggestions from your tabs, bookmarks and history
- Bookmarks with folders, brought in from Chrome or from Feather on Windows
- History, downloads, find in page, desktop site, print or save as PDF, share, shortcuts on the Home screen
- Light and dark theme, and a choice of search engine

| | |
|---|---|
| ![Address bar, find in page, history](../docs/images/android/more.png) | ![Dark theme](../docs/images/android/dark.png) |

## How it's built

Pages are shown by **Android System WebView**, the Chromium engine that every Android phone already has and that the
Play Store keeps up to date. The app itself is plain Java with no libraries.

| Part | File (`app/src/main/java/...`) |
|---|---|
| the window, tabs, menu, Back, questions from pages | `BrowserActivity` |
| one tab: its page, sleeping, freeing, waking | `Tab` |
| which tabs give their memory back | `Saver` |
| address bar and suggestions | `Omnibox`, `Address` |
| new tab page, tab list, lists, settings | `Home`, `TabsPanel`, `ListPanel`, `SettingsPanel` |
| history, bookmarks, settings | `History`, `Bookmarks`, `Settings` (the history and bookmark files have the same format as on Windows) |
| downloads | `Downloads` |

## How it saves memory

1. **An empty tab is a drawing.** The new tab page starts no engine.
2. **Two background tabs stay ready, the rest are freed** once you've been away from them for ten seconds. A freed tab
   keeps its title, its back list and its place on the page in a small file, and loads again when you pick it.
3. **After five minutes** in the background those two are freed as well. Both numbers are in Settings.
4. **When you leave the app**, only the tab in front stays, and Android may take the engine back before it closes
   other apps.
5. **Left alone:** tabs that play sound or hold something you typed, and sites you've chosen to keep ready.
6. After a restart, only the tab in front loads.

7. After freeing tabs, Feather asks the engine to clean up at once instead of whenever it next would.

The price: going back to a tab you left a while ago loads the page again, which takes a moment and some data.

## What's different from Chrome, and from Feather for Windows

- **No extensions.** Android's engine doesn't have them; Chrome on Android doesn't either.
- **No sync with a Google account.** Bookmarks come over as a file: the three dots on the Bookmarks screen read
  Chrome's export and the `bookmarks.json` of Feather for Windows.
- **Incognito runs as a separate process with its own data folder**, which is deleted when the last incognito tab
  closes.
- A page with a bad security certificate can't be opened at all; there's no "continue anyway".
- **One engine process for all tabs.** That's how Android's engine works inside an app. It's part of why Feather uses
  less memory, but sites are kept apart less strictly than in Chrome, which gives most sites a process of their own.
  When a page brings the engine down, every open page loads again.
- No page translation, no notifications from websites, and no sound once you've left the app for a while.
- Passwords are filled in by Android's own password service (Google's or another one you've chosen), not by Feather.

## Build it

With Android Studio, open this folder. Or, with the Android SDK and Java 17 or newer:

```sh
./gradlew assembleRelease        # app/build/outputs/apk/release/app-release.apk
```

An update only installs over a copy that was signed with the same key. The key isn't in this repository. Put it next to
this file, with a `signing.properties` that names it:

```
storeFile=feather-signing.p12
alias=feather
password=...
```

## Licence

MIT, like [the rest of Feather](../README.md#licence). The app has no libraries, lists or pictures by others in it. The engine
is the one that comes with Android.

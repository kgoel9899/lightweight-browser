# What was tested

Every push that touches the Android version builds it and tests it on an **Android 16 emulator** at GitHub. The tests
tap, type and press Back as a person would, then look at the screen and, through DevTools, at the pages. The newest
build, screenshots and figures are on the
[`android-test-images` branch](https://github.com/kgoel9899/lightweight-browser/tree/android-test-images/images).

On 27 December 2026 all 58 checks passed on Android 16 and on Android 9, the oldest version that Feather runs on. The
signed file from [`release`](release) was installed and started on both.

| Part | What it checks |
|---|---|
| pages | typing an address, links, links that open a new tab, Back all the way out, Forward |
| address bar | suggestions from history, picking one, Go on the phone's keyboard, Enter on a real one |
| memory saver | which tabs are freed and when, coming back to the same place with the way back intact, tabs with typed text or sound left alone, leaving the app |
| lists | bookmarks, history, downloads, files that a page makes itself, choosing a file to upload |
| errors | an address nobody answers at, a bad certificate, links that want another app |
| incognito | no cookies from the normal window, nothing in the history, data deleted at the end |
| restart, engine trouble | tabs come back but only one loads; the page returns after Android takes the engine away |
| look | dark theme, turning the phone, a page over the whole screen |
| real sites | Wikipedia, GitHub, BBC News, Hacker News, and Google's sign-in page opening |
| logic, without a phone | addresses, history, bookmark files (Windows, Chrome, HTML), settings, the rules for freeing tabs |

## Memory

Measured on 26 December 2026 on the emulator (Android 16, 3.5 GB of memory, Chrome 133 and WebView 133), one browser
at a time. The same ten sites as in the Windows test: BBC News, GitHub, MDN, Stack Overflow, YouTube, The Guardian,
Hacker News, IMDb, Reddit and Wikipedia, with Wikipedia in front at the end. The figure is PSS, Android's own measure,
added up over all of the browser's processes, swapped-out memory included.

| | Feather | Chrome |
|---|---|---|
| One empty tab | 16 MB, 16 MB | 217 MB, 218 MB |
| Ten sites opened, one every 8 seconds | 549 MB, 585 MB | 1,062 MB, 1,086 MB |
| Three minutes later | **420 MB, 441 MB** | 1,023 MB, 1,040 MB |
| 30 seconds after leaving the app | 325 MB, 381 MB | 1,008 MB, 1,036 MB |

### What the numbers do and don't say

- **The saving comes from keeping three pages where Chrome keeps all of them, and from running them in one process.**
  A single page should cost about the same in both, because it's the same engine. That wasn't measured by itself.
- Two rounds on an emulator, not a real phone. Phones have other screens, graphics chips and amounts of memory. A phone
  that is short of memory closes Chrome's background pages by itself, and then the gap gets smaller.
- Chrome 133 is what the emulator comes with. The one on a phone is newer.
- Going back to a freed tab loads it again. Chrome's tabs were still there.

## Not tested

- A real phone, and any phone maker's own version of Android.
- Signing in with a real Google account, and passwords filled in by Android.
- Video and sound from real sites (the emulator's video had to be switched off), video calls, camera, microphone and
  location.
- Speed and battery.

## Run them yourself

With a phone or an emulator connected, Node 22 or newer, and Feather installed. **It clears Feather's data on that
phone.** Some checks need `adb root`, which emulators with Google APIs allow and phones don't.

```sh
node android/tests/run.mjs
node android/tests/compare-memory.mjs 1
```

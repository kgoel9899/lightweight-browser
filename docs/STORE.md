# Putting Feather in the Microsoft Store

The Store signs the app, so people who install it from there see no "Windows protected your PC". Everything that
doesn't need your account is ready: the package, the pictures and the texts below. Checked against Microsoft's
documentation on 27 December 2026.

## Steps

1. **Open a developer account** at [storedeveloper.microsoft.com](https://storedeveloper.microsoft.com). Pick
   *Individual*. There's no fee. Microsoft asks for a government ID and a selfie. The country can't be changed later.
2. **Reserve a name** in Partner Center: *Apps and games > New product > MSIX or PWA app*. If "Feather" is taken, try
   "Feather Browser".
3. **Copy the identity.** Open *Product identity* and put its values into
   [`store/identity.json`](../store/identity.json), exactly as they stand:

   | In Partner Center | In `identity.json` |
   |---|---|
   | Package/Identity/Name | `name` |
   | Package/Identity/Publisher (starts with `CN=`) | `publisher` |
   | Package/Properties/PublisherDisplayName | `publisherDisplayName` |
   | the name you reserved | `displayName` |

4. **Get the package.** Push that change, wait for the green run under *Actions* and download `feather-store` from it.
   The `.msix` file is inside. On your own PC with the Windows SDK, `./store/pack.ps1` makes the same file.
5. **Put the privacy policy online.** The Store wants a public web address for [PRIVACY.md](PRIVACY.md). This
   repository is private, so its own address doesn't work. A public gist or any page of yours does. Read it first: it's
   published in your name.
6. **Start the submission** and fill in the pages with the texts below. *Submission options* asks why the app needs
   `runFullTrust`; the answer is below too.
7. **Share by link only**, if you like: under *Pricing and availability > Discoverability* pick "Make this product
   available but not discoverable in the Store". Friends then install it from the link that you send.
8. **Submit.** Microsoft reviews the app and may ask for changes.

For a new version, raise `version` in `identity.json` (the last of the four numbers has to stay 0) and submit the new
package.

## Texts for the submission

**Price:** free. **Category:** Utilities & tools.

**Description**

> Needs the Microsoft Edge WebView2 Runtime, which Windows 11 and up-to-date Windows 10 already have.
>
> Feather is a small web browser that keeps its memory use low. It draws its own window, tabs and new tab page, and
> shows web pages with the Chromium engine that comes with Windows, so pages look and work the way you expect.
>
> Tabs that you haven't used for a minute go to sleep, and their memory goes back to your PC. They wake when you
> click them. You decide how soon they sleep and which sites always stay awake.
>
> - Tabs that you can drag, pin, mute and pull out into a window
> - The keyboard shortcuts you already know
> - Extensions from the Chrome Web Store, and import of the bookmarks, history, settings, open tabs and extensions that you have in Chrome
> - A built-in ad and tracker blocker, with a switch for each site
> - Profiles, incognito windows, bookmarks, history, downloads, find, print and full screen
> - A light and a dark theme
> - No ads, no account and no tracking by Feather
>
> Feather isn't made by or connected to Google or Microsoft. Bookmarks and passwords don't sync with a Google account.

**Short description:** A small web browser that puts background tabs to sleep and uses less memory.

**App features:** Sleeping tabs / Chrome Web Store extensions / Import from Chrome / Familiar shortcuts / Profiles and
incognito windows

**Keywords:** browser, web browser, lightweight, low memory, tabs, extensions, fast

**Pictures:** the three screenshots and the 300 x 300 icon in [`store/listing/`](../store/listing). Take new ones with
`node tests/run.mjs store-pictures` on a large screen.

**Why `runFullTrust` is needed**

> Feather is an ordinary Win32 desktop program in an MSIX package. It draws its own windows and shows web pages with the
> WebView2 Runtime, which needs a full-trust process. With the person's consent it reads bookmarks, settings and extensions from
> Chrome's folder to import them. It installs no drivers or services and doesn't ask for administrator rights.

**Notes for certification**

> No sign-in is needed. Feather is a web browser on the Chromium engine of the WebView2 Runtime, which Microsoft keeps up
> to date. To see the memory saver, open a few pages, wait a minute and choose More tools > Memory in the menu.

**Age rating:** the questionnaire is yours to answer. The answer that matters is that this is a web browser, so people
can open any website with it.

## How the package is checked

Every push builds it and tests it on Windows: `tests/store.ps1` installs it, opens it from the Start menu, runs the usual
tests in it and removes it. `tests/store-check.ps1` runs Microsoft's own App Certification Kit. That kit has one optional
check, "Blocked executables", which notes that Feather can open Windows Settings and the Downloads folder. It matters only
for Windows in S mode and doesn't hold up a submission.

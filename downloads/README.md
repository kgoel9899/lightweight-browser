# Download Feather 1.0.0

Feather is a small, fast web browser that works like Chrome and uses much less memory.

## Which file?

| You have | Pick |
|---|---|
| Windows 10 or 11 (64-bit) | [Feather-Setup-1.0.0.exe](https://github.com/kgoel9899/lightweight-browser/raw/main/downloads/Feather-Setup-1.0.0.exe) |
| Windows, and you'd like to try the Rust version | [FeatherRust-Setup-1.0.0.exe](https://github.com/kgoel9899/lightweight-browser/raw/main/downloads/FeatherRust-Setup-1.0.0.exe) (the same browser, and both can be installed side by side) |
| An Android phone, version 9 or newer | [Feather-1.0.0.apk](https://github.com/kgoel9899/lightweight-browser/raw/main/android/release/Feather-1.0.0.apk) ([steps](../android/INSTALL.md)) |

## Install it on Windows

1. Download the file and open it. If the browser you download it with says that the file isn't commonly downloaded, choose to keep it.
2. Windows shows "Windows protected your PC", because the installer isn't signed ([why](#its-not-signed-is-it-safe)). Click **More info**, then **Run anyway**.
3. Follow the installer. It needs no administrator rights.

To bring your things over from Chrome, close Chrome and open **Import from Chrome** in Feather's menu. To remove Feather, go to Windows Settings > Apps.

## It's not signed. Is it safe?

Windows warns because the installer has no signature. A signature that Windows trusts means paying for a certificate or
going through the Microsoft Store, and Feather has neither. The warning says that Microsoft doesn't know who made the file,
not that it found something bad. You don't have to take our word for the rest:

- **You can read all of it.** The whole source is in this repository, and you can
  [build the installer yourself](../README.md#build-it).
- **It has no account, ads, analytics or server of its own.** The people who make Feather can't see what you do in it.
- **What it does send:** letters you type in the address bar go to Google for search suggestions, which you can turn off in
  Settings, and never from incognito windows. If you use extensions from the Chrome Web Store, it asks Google for them and
  their updates. The websites you open, your search engine and the engine by Microsoft (on Windows) or Google (on Android)
  get what they'd get in other browsers. The [privacy policy](../docs/PRIVACY.md) lists it for Windows.
- **It needs no administrator rights** on Windows, and uninstalls like any other app.

No outside company has reviewed it.

**Check your download.** This shows whether you have the same file as the one here. In PowerShell, run
`Get-FileHash .\Feather-Setup-1.0.0.exe` and compare the SHA-256:

```
bdbaf72f9063663f5be2d4c8adaa3a4aee7d533cb54a7a6318afb676824ae193  Feather-Setup-1.0.0.exe
a1ac84aef99b5f401449578ff0b49f37544639d97a405c0f196f9fc4ad6bb0a8  FeatherRust-Setup-1.0.0.exe
7b78b2f7ffadb1dbef33eca842d00ec0eebb5e23ee95ea9bc940ed3e40fdedc6  Feather-1.0.0.apk
```

Feather's own code is under the [MIT licence](../LICENSE). The parts by others keep theirs, which are installed with the app.

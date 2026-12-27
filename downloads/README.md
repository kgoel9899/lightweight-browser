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
2. Windows shows "Windows protected your PC", because the installer isn't signed yet. Click **More info**, then **Run anyway**.
3. Follow the installer. It needs no administrator rights.

To bring your things over from Chrome, close Chrome and open **Import from Chrome** in Feather's menu. To remove Feather, go to Windows Settings > Apps.

## Check the file

`Get-FileHash` in PowerShell should show the same SHA-256 as here:

```
bdbaf72f9063663f5be2d4c8adaa3a4aee7d533cb54a7a6318afb676824ae193  Feather-Setup-1.0.0.exe
a1ac84aef99b5f401449578ff0b49f37544639d97a405c0f196f9fc4ad6bb0a8  FeatherRust-Setup-1.0.0.exe
7b78b2f7ffadb1dbef33eca842d00ec0eebb5e23ee95ea9bc940ed3e40fdedc6  Feather-1.0.0.apk
```

Feather's own code is under the [MIT licence](../LICENSE). The parts by others keep theirs, which are installed with the app.

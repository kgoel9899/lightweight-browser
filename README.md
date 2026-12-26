# Feather

A small, fast web browser for Windows that works like Chrome and is built to use less memory.

Feather draws its own window, tabs, address bar and new tab page in plain Win32 code, and shows
web pages with the Chromium engine that already ships with Windows (Microsoft Edge WebView2).
Websites, video, passwords, developer tools and Chrome extensions run on the same engine family
as Chrome, without a second copy of Chromium on your disk.

Two versions live here:

| Folder  | What it is                          | State       |
|---------|-------------------------------------|-------------|
| `cpp/`  | C++20, Win32, no framework          | in testing  |
| `rust/` | The same browser written in Rust    | coming next |

This is work in progress. The documents in `docs/` and the test images are being added as each
part is checked.

## Build the C++ version

It is cross-compiled with MinGW-w64, from Linux, WSL or MSYS2:

```sh
sudo apt install g++-mingw-w64-x86-64-posix nsis make
cd cpp && make -j
```

The result is `cpp/build/Feather.exe`. It needs the WebView2 runtime, which Windows 11 and
up-to-date Windows 10 already have.

# Security

Report a problem through **Security > Report a vulnerability** on GitHub, or privately to the owner of this
repository. Please don't open a public issue for it.

- **Pages** run in Chromium's sandbox, in the WebView2 engine that Windows updates by itself. Site isolation is on.
- **Extensions** run in the engine as they do in Chrome. Packages are checked for a valid signature by the
  extension's own key. One from a folder is trusted because you picked it.
- **Passwords and cookies** are kept by the engine, encrypted for your Windows user. Feather never reads them.
- **Incognito** windows use the engine's private mode and leave nothing in Feather's own files.
- **What's sent out:** what you type in the address bar goes to Google for suggestions, as in Chrome, unless you
  switch it off in Settings; never from an incognito window. Feather itself collects nothing.

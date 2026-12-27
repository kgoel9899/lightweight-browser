# Giving Feather to friends

An installer that isn't signed makes Windows show "Windows protected your PC". The installer still works; the
warning says that Microsoft doesn't know who made it. Checked against Microsoft's documentation on 25 December 2026.

## Without a warning: the Microsoft Store

1. Register as an individual developer. Microsoft lists no fee for individuals; it checks your identity.
2. Take the MSIX package that every push makes.
3. Submit it. Microsoft reviews the app and **signs the package itself, for free**.
4. Send friends the Store link. It installs with no SmartScreen warning and updates by itself.

An app can be left out of Store search and shared by link only. The package is ready: [STORE](STORE.md) has the steps
and every text to paste.

## Today: send the link or the installer

The installers are on the [release page](https://github.com/kgoel9899/lightweight-browser/releases/latest). While this repository is private, only people you've added to it
can open that page, so send the others the file itself.

Your friend opens `Feather-Setup-1.0.0.exe`, clicks **More info**, then **Run anyway**. That happens once. Send
the file in a way that shows it's from you. The release page lists the checksums, so that they can tell it's the same file:

```powershell
Get-FileHash .\Feather-Setup-1.0.0.exe
```

It installs for one user, needs no administrator rights and can be removed under Settings > Apps.

## Signing it yourself

| Way | Cost | Warning goes away? |
|---|---|---|
| Microsoft Store (MSIX) | free | yes |
| SignPath Foundation | free, for open-source projects it accepts | as downloads build up a reputation |
| Azure Artifact Signing | monthly fee; individuals only in the USA and Canada | as downloads build up a reputation |
| Ordinary (OV) certificate | about $150 to $300 a year | as downloads build up a reputation |
| Extended (EV) certificate | from about $400 a year | no longer at once, since 2024 |

A certificate you make yourself doesn't help: friends would have to install it as trusted first, which is a worse
habit than clicking past the warning.

Sources: [code signing options](https://learn.microsoft.com/en-us/windows/apps/package-and-deploy/code-signing-options),
[getting started with the Microsoft Store](https://learn.microsoft.com/en-us/windows/apps/publish/faq/get-started-with-the-microsoft-store).

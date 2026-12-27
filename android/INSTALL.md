# Put Feather on a phone

## On yours

1. Open [`Feather-1.0.0.apk`](release/Feather-1.0.0.apk) on the phone.
2. Android says that this source isn't allowed to install apps. Tap **Settings**, turn on **Allow from this source**,
   and go back. That's asked once for the app you opened the file with.
3. Tap **Install**. If Play Protect asks to scan the app first, let it.
4. To have links open in Feather: its menu, **Settings**, **Make Feather the default browser**.

On newer Samsung phones, **Auto Blocker** stops apps from outside the stores and is on from the start (One UI 6.1.1 and
later). Turn it off in **Settings > Security and privacy > Auto Blocker**, install Feather, and turn it back on.

An update is the same file with a higher number. It installs over the old one and keeps your tabs and bookmarks, as long
as it's signed with the same key.

## For friends

Send them the APK by Drive, Telegram or e-mail and have them do the same three steps. WhatsApp works too when it's sent
as a document.

It has to be an Android phone, version 9 or newer. An iPhone can't run it.

### What changes in 2027

Google has begun to require that apps on certified phones come from developers it has verified. Checked on
26 December 2026:

- Since 30 September 2026 this applies in Brazil, Indonesia, Singapore and Thailand, first to apps from app stores that
  take part. The rest of the world is planned for 2027, with no date for India yet.
- After that, a phone can still install an app like this one, in one of three ways: over a cable with `adb`; after its
  owner allows unverified apps in the developer options, which takes a restart and a one-time wait of 24 hours; or from
  someone with Google's free account for hobbyists, which covers up to 20 devices and needs no ID.

Sources: [Android Developers blog](https://developer.android.com/blog/posts/android-developer-verification-rolling-out-to-all-developers-on-play-console-and-android-developer-console),
[Android Authority](https://www.androidauthority.com/how-to-bypass-android-developer-verification-sideloading-rules-3718002/).

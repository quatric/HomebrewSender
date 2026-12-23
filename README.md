# Homebrew Sender

A small iOS, Android and desktop app (Wii, Wii U, 3DS and Switch) for sending `.dol` / `.elf` homebrew builds to a Wii or Wii U
running the Homebrew Channel (or any other [wiiload](https://github.com/devkitPro/wiiload)
listener) over your local network, with no need for a laptop in the room.

## Features

- Choose your console: Wii / Wii U (wiiload, port 4299), 3DS (3dslink, port 17491) or Switch (nxlink, port 28280)
- "Scan" finds the console on your Wi-Fi subnet automatically
- Share the loaded file from inside the app

- Enter the console's IP address (remembered between launches)
- Pick a `.dol`/`.elf` from Files, or send one straight from Safari/AirDrop/etc. via "Open In"
- Implements the real wiiload TCP protocol (port 4299): `HAXX` header + zlib-compressed
  payload, using the system's real zlib (`compress2`) linked via a bridging header,
  not a reimplementation
- Light/Dark/System appearance toggle

## Desktop apps

Native apps for macOS, Windows and Linux, in the way of [DazzleRecorder](https://github.com/quatric/DazzleRecorder) and
[mobipeg](https://github.com/quatric/mobipeg): one portable C core (`desktop/src/hbs_core.c`: wiiload, 3dslink and nxlink,
a Wi-Fi scan, and its own zlib compressor, so nothing else is linked) with a native window per system and no web view.
Your files are never uploaded anywhere (see [Crash reports](#crash-reports) for the one thing that is sent). Get a download from the [Releases](https://github.com/quatric/HomebrewSender/releases) page:

| Download | Runs on |
|---|---|
| `HomebrewSender-macos-universal-app.zip` | Cocoa, Universal 2 (Intel and Apple silicon), macOS 10.9 or later |
| `HomebrewSender-macos-legacy-ppc-i386-app.zip` | Cocoa, PowerPC (G3, G4, G5) on Mac OS X 10.3.9 or later, Intel on 10.4 or later: **Homebrew Sender Legacy** |
| `HomebrewSender-<x86_64, x86, aarch64>-windows-setup.exe` | Win32 installer; x86 and x86_64 run on Windows XP and later |
| `HomebrewSender-<x86_64, x86, aarch64>-windows-gnu.zip` | the same app without an installer |
| `HomebrewSender-<target>-linux-gnu.tar.gz` / `-linux-musl.tar.gz` | X11 (also on Wayland through XWayland), x86_64, x86, aarch64 and armhf |
| `HomebrewSender-<version>.apk` | Android 7.0 or later (to update from 1.2.3 or older, uninstall first: the signing key changed) |
| `HomebrewSender-<version>.ipa` | iOS 16 or later; unsigned, so sign it yourself or sideload it with a tool that does |

Drag a file onto the window or pick one; downloading from a link works for `http` links only. The macOS apps are ad-hoc
signed, not notarized: open them with right-click › Open the first time. The Linux app asks for files with `zenity` or
`kdialog`.

### Updates

The apps check the newest GitHub release when they start, offer it, download the archive for their platform, verify it
against the release's `SHA256SUMS.txt` (an update without a matching checksum is refused), swap it in and relaunch. Where
that cannot work, they open the release page. Set `HOMEBREWSENDER_NO_UPDATE_CHECK=1` to turn the check off.

### Building

```sh
make -C desktop test                       # protocol, zlib and updater tests (mock wiiload/3dslink/nxlink listeners)
desktop/scripts/build-macos.sh             # Universal 2 app, with Xcode's command line tools
desktop/scripts/build-legacy-mac.sh        # PowerPC and Intel app, in the powerpc-apple-darwin8 toolchain
desktop/scripts/build-all.sh <targets>     # Windows and Linux, cross-built with zig or llvm-mingw
```

The legacy app is built in `ghcr.io/variantxyz/gcc-powerpc-apple-darwin8:build-gcc-14.2-MacOSXSDK10.4u` (with clang
added), as the release workflow does; it checks that the PowerPC slice only uses what Mac OS X 10.3.9 has. The Windows
build uses llvm-mingw's msvcrt toolchain and checks that the programs do not need the Universal CRT or any API Windows XP
lacks.

Pushing a tag such as `v1.2.0` builds everything with GitHub Actions (`.github/workflows/desktop.yml`) and publishes the
installers, zips, APK, IPA and `SHA256SUMS.txt` as a release.

## Crash reports
When the app crashes, an anonymous crash report goes to the developer's [Sentry](https://sentry.io), so the crash can be fixed:
what crashed and where, the call stack, the app's version, and the name and version of the operating system and the type of
device. There are no file names, no console addresses, nothing from the files you send and nothing about you: no name, no
account, no IP address is kept (Sentry's servers do note the country and city a report comes from), no screenshots are
taken and nothing is tracked while you use the app. Nothing is sent when nothing crashed.
- **iOS and Android** use the Sentry SDK, in released builds only (not in builds you make yourself with the debug configuration).
- **macOS, Windows and Linux** leave a few lines in the temporary folder when the app crashes, and the next time it starts they
  are sent with the `curl` that comes with the system, then deleted. It needs nothing installed; on a computer without `curl`,
  or with software too old to reach Sentry (Windows XP and 7, old Macs), nothing is sent and nothing else changes. To switch it
  off, set the environment variable `DO_NOT_TRACK=1` (or `NO_CRASH_REPORT=1`). The code is `desktop/src/crashreport.h`.

## Requirements

- iOS: Xcode 16+, iOS 16+
- Android: JDK 17, Android SDK 35, Android 7.0+ (API 24) device

## Building

**iOS:** open `HomebrewSender.xcodeproj` in Xcode, select your signing team, and run.

**Android:** the app lives in `android/` (Kotlin + Jetpack Compose).

```sh
cd android
./gradlew assembleRelease   # app/build/outputs/apk/release/app-release.apk
./gradlew testDebugUnitTest # protocol tests against mock wiiload/3dslink/nxlink listeners
```

On Android, files can be picked from the system file picker, opened from another app
("Open with"), or shared to Homebrew Sender from the share sheet (files or links).
Compression uses `java.util.zip.Deflater`, which is backed by the platform's zlib.

## Protocol notes

The header layout and compression scheme were verified against devkitPro's
reference [`wiiload` source](https://github.com/devkitPro/wiiload/blob/master/source/main.c)
rather than reimplemented from memory.


---

## Contact

- Email: quatricsoftware@gmail.com
- Discord: https://discord.gg/GDsUqK498S

---

More open-source projects from [quatric software](https://quatricsoftware.com/).

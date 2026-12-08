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

**Windows and Linux** use a [Tauri](https://tauri.app) app: the window is plain HTML/JS (`desktop/ui`) and the network side
is Rust (`desktop/src-tauri/src`), which opens the TCP connections to the console itself and implements wiiload, 3dslink
and nxlink, using `flate2` for the zlib stream. Nothing is uploaded anywhere. Get an installer from the
[Releases](https://github.com/quatric/HomebrewSender/releases) page.

```sh
cd desktop
npm install
npm run dev                          # run it
npm run build                        # installers in src-tauri/target/release/bundle
(cd src-tauri && cargo test)         # protocol tests against mock wiiload/3dslink/nxlink listeners
```

On Linux the build needs `libwebkit2gtk-4.1-dev`, `libayatana-appindicator3-dev`, `librsvg2-dev` and `patchelf`.

**macOS** uses a native Cocoa app (`macos/`, plain C and Objective-C, no web view), so it can run on much older Macs than
a web view allows, as in [DazzleRecorder](https://github.com/quatric/DazzleRecorder):

| Download | Runs on |
|---|---|
| `HomebrewSender-macos-universal-app.zip` | Universal 2 (Intel and Apple silicon), macOS 10.9 or later |
| `HomebrewSender-macos-legacy-ppc-i386-app.zip` | PowerPC (G3, G4, G5) on Mac OS X 10.3.9 or later, Intel on 10.4 or later: **Homebrew Sender Legacy** |

Drag a file onto the window or use "Open With"; downloading from a link works for `http` links only. The protocol code
(`macos/src/hbs_core.c`) has native tests against mock wiiload, 3dslink and nxlink listeners (`make -C macos test`).
`macos/scripts/build-macos.sh` builds the Universal 2 app with Xcode's command line tools, and
`macos/scripts/build-legacy-mac.sh` cross-builds the legacy app in the `powerpc-apple-darwin8` toolchain
(`ghcr.io/variantxyz/gcc-powerpc-apple-darwin8:build-gcc-14.2-MacOSXSDK10.4u`, with clang added), as the release workflow
does; it checks that the PowerPC slice only uses what Mac OS X 10.3.9 has. The apps are ad-hoc signed, not notarized: open
them with right-click › Open the first time.

Pushing a tag such as `v1.1.1` builds everything with GitHub Actions (`.github/workflows/desktop.yml`) and publishes the
installers and zips as a release.

## Requirements

- iOS: Xcode 15+, iOS 16+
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

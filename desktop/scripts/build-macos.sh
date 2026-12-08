#!/bin/sh
# Builds "Homebrew Sender.app" for current Macs: Universal 2 (Intel + Apple
# silicon) for macOS 10.9 or later (the arm64 slice is always 11.0 or later),
# the oldest macOS the current Xcode can target. It is the same Cocoa app as the
# legacy build; Macs older than 10.9 run "Homebrew Sender Legacy"
# (scripts/build-legacy-mac.sh). Needs Xcode's command line tools:
#   VERSION=1.2.3 desktop/scripts/build-macos.sh          into desktop/build/native/out
#   ARCHS=arm64 MACOSX_MIN=11.0 desktop/scripts/build-macos.sh   a single-architecture build
set -e
cd "$(dirname "$0")/.."
B=$PWD/build/native
OUT=$B/out
ARCHS=${ARCHS:-"x86_64 arm64"}
MIN=${MACOSX_MIN:-10.9}
VERSION=${VERSION:-0.0.0-dev}
ARCHFLAGS=
for a in $ARCHS; do ARCHFLAGS="$ARCHFLAGS -arch $a"; done
mkdir -p "$B" "$OUT"

# manual retain/release, so no ARC
clang $ARCHFLAGS -mmacosx-version-min=$MIN -fno-objc-arc -O2 -Wall -Wno-deprecated-declarations \
  -DAPP_VERSION=\"$VERSION\" -Isrc src/gui_cocoa.m src/updater_mac.m src/hbs_core.c src/hbs_zlib.c src/updater.c src/sha256.c src/http.c -framework Cocoa -o "$B/HomebrewSender"

APP="$OUT/Homebrew Sender.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cp "$B/HomebrewSender" "$APP/Contents/MacOS/HomebrewSender"
sed -e "s/@VERSION@/$VERSION/g" -e "s/@MACOSX_MIN@/$MIN/" \
    -e 's|<key>NSPrincipalClass</key>|<key>NSHighResolutionCapable</key><true/><key>NSPrincipalClass</key>|' \
    -e 's|com.quatricsoftware.homebrewsender.legacy|com.quatricsoftware.homebrewsender|' \
  resources/Info.plist > "$APP/Contents/Info.plist"
printf 'APPL????' > "$APP/Contents/PkgInfo"
# a modern .icns with the Retina sizes (the legacy one only has the classic sizes)
cp resources/AppIcon-modern.icns "$APP/Contents/Resources/AppIcon.icns"
# not notarized, but a signature keeps Apple silicon from calling the app damaged
codesign --force --deep --sign - "$APP"
echo "built $APP"

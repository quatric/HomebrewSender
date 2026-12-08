#!/bin/sh
# Cross-builds Homebrew Sender for Windows and Linux. Nothing else is needed:
# the compressor is built in, and libX11 is loaded at run time.
#   ZIG=/path/to/zig scripts/build-all.sh [target ...]
# Targets are Zig triples; the default is the full list below.
#
# Windows XP and 7 need binaries linked against msvcrt.dll (Zig links the Universal
# CRT, which Windows 7 lacks). Point these at llvm-mingw (msvcrt) or MinGW-w64
# compilers to use them instead:
#   WIN_CC_x86_64=x86_64-w64-mingw32-clang WIN_CC_x86=i686-w64-mingw32-clang
#   WIN_CC_aarch64=aarch64-w64-mingw32-clang  (optional, for Windows on Arm)
set -e
cd "$(dirname "$0")/.."
VERSION=${VERSION:-0.0.0-dev}
ZIG=${ZIG:-zig}
OUT=${OUT:-dist}
CACHE=${ZIG_CACHE:-$PWD/build/zig-cache}
export ZIG_GLOBAL_CACHE_DIR=$CACHE ZIG_LOCAL_CACHE_DIR=$CACHE

TARGETS=${*:-"x86_64-windows-gnu x86-windows-gnu aarch64-windows-gnu \
x86_64-linux-gnu.2.31 x86-linux-gnu.2.31 aarch64-linux-gnu.2.31 arm-linux-gnueabihf.2.31 \
x86_64-linux-musl aarch64-linux-musl"}

COMMON="-O2 -Wall -Wextra -Wno-missing-field-initializers -Wno-unused-parameter -std=gnu11 -Isrc -DAPP_VERSION=\"$VERSION\""
CORE="src/hbs_core.c src/hbs_zlib.c src/updater.c src/sha256.c src/http.c"

for t in $TARGETS; do
  name=$(echo "$t" | sed 's/\.2\.31$//')
  b=build/$name; mkdir -p $b "$OUT/$name"
  CC="$ZIG cc -target $t"
  XPLD=
  case $t in
  *windows*)
    ext=.exe
    # no pthread, no zlib: Winsock, WinInet and the common controls
    LIBS="-lws2_32 -lwininet -lcomctl32 -lcomdlg32 -lshell32 -lgdi32 -luser32 -ladvapi32 -Wl,--subsystem,windows"
    SRC="$CORE src/gui_win32.c src/updater_win.c"
    RC=resources/windows/app.rc
    case $t in
    x86_64-*)  wcc=$WIN_CC_x86_64;  xp=1; xpver=2 ;;
    x86-*)     wcc=$WIN_CC_x86;     xp=1; xpver=1 ;;
    aarch64-*) wcc=$WIN_CC_aarch64; xp= ;;
    esac
    if [ -n "$wcc" ]; then
      CC="$wcc"; LIBS="$LIBS -static"
      # Windows XP (5.1; XP x64 is 5.2) can only load a binary that asks for no more than that
      [ -n "$xp" ] && XPLD="-Wl,--major-os-version=5,--minor-os-version=$xpver,--major-subsystem-version=5,--minor-subsystem-version=$xpver"
      # the resources (icon, visual styles, version) with the toolchain's resource compiler
      windres=$(echo "$wcc" | sed 's/-clang$/-windres/;s/-gcc.*$/-windres/')
      if command -v "$windres" >/dev/null 2>&1; then
        (cd resources/windows && $windres -O coff -DVERSION_NUMBERS="$(echo "$VERSION" | sed 's/-.*//;s/\./,/g'),0" app.rc "../../$b/app.res.o")
        RC=$b/app.res.o
      else
        RC=
        echo "warning: no $windres; $name will have no icon or visual styles" >&2
      fi
    else
      [ -n "$xp" ] && echo "warning: $name built with Zig links the Universal CRT and will not start on a stock Windows 7" >&2
    fi
    ;;
  *linux*)
    ext=
    LIBS="-lpthread -lm -ldl"
    SRC="$CORE src/gui_x11.c"
    RC=
    ;;
  *) echo "unsupported target $t" >&2; exit 1 ;;
  esac
  echo "== $name ($CC)"
  $CC $COMMON $SRC $RC $LIBS $XPLD -o "$OUT/$name/HomebrewSender$ext"
  case $t in
  *linux*)
    cp resources/AppIcon.png "$OUT/$name/homebrewsender.png"
    cp resources/homebrewsender.desktop "$OUT/$name/"
    ;;
  esac
done

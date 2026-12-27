#!/usr/bin/env bash
# Build the screen for the Pi on this machine: build/groovebox-screen, an ARMv6
# program for the Zero W. Seconds, against many minutes on the Pi's one core.
#
#   ./pi-build.sh       needs clang, lld, llvm, dpkg and python3 (any Debian or Ubuntu)
#
# The first run also fetches the Pi's headers and libraries (pi-sysroot.py) and
# builds raylib; both stay in ~/.cache/rodeo-groovebox. Delete that to start again.
# It never talks to the Pi: pi-update.sh does, with what this builds.
#
# PI_SUITE is the Pi's OS release (VERSION_CODENAME in its /etc/os-release).
# PI_MIRROR is another Raspbian mirror.
set -euo pipefail

cd "$(dirname "$0")"
SUITE=${PI_SUITE:-trixie}
CACHE=${XDG_CACHE_HOME:-$HOME/.cache}/rodeo-groovebox
SYSROOT=$CACHE/sysroot-$SUITE
RAYLIB_TAG=$(sed -n 's/^RAYLIB_TAG *?= *//p' Makefile)

# Debian names some of LLVM's tools only by version (llvm-ar-19)
tool() { command -v "$1" || compgen -c "$1-" | grep -xE "$1-[0-9]+" | sort -V | tail -1 | grep .; }
missing=()
for t in clang clang++ ld.lld llvm-ar llvm-readelf dpkg-deb python3 git make; do
    tool $t >/dev/null || missing+=($t)
done
[ ${#missing[@]} = 0 ] || {
    echo "missing: ${missing[*]} (on Debian or Ubuntu: sudo apt install clang lld llvm dpkg python3 git make)"
    exit 1
}
CLANG=$(tool clang) CLANGXX=$(tool clang++) LLD=$(tool ld.lld) AR=$(tool llvm-ar) READELF=$(tool llvm-readelf)

mkdir -p "$CACHE" build
if [ ! -d "$SYSROOT" ]; then
    echo "fetching the Pi's libraries (once)"
    ./pi-sysroot.py "$SYSROOT" --suite "$SUITE" ${PI_MIRROR:+--mirror "$PI_MIRROR"}
fi

# The Zero W's core, and the hard-float ABI Raspberry Pi OS uses; a fixed
# address, like its own compiler (position-independent code is slower on ARMv6)
ARM="--target=arm-linux-gnueabihf -mcpu=arm1176jzf-s -mfpu=vfp -mfloat-abi=hard -marm -fno-pie --sysroot=$SYSROOT"
# raylib's Makefile sets no optimization for this platform, and the Zero needs it.
# Its folder is named for the flags too, so changing them builds it again.
RAYLIB_CC="$ARM -O2 -I$SYSROOT/usr/include/libdrm"
RAYLIB=$CACHE/raylib-$RAYLIB_TAG-$SUITE-$(echo "$RAYLIB_CC" | sha256sum | cut -c1-8)

if [ ! -f "$RAYLIB/src/libraylib.a" ]; then
    echo "building raylib $RAYLIB_TAG (once)"
    rm -rf "$RAYLIB" "$RAYLIB.part"
    git -c advice.detachedHead=false clone -q --depth 1 --branch "$RAYLIB_TAG" \
        https://github.com/raysan5/raylib.git "$RAYLIB.part"
    # its Makefile looks for libdrm in this machine's /usr/include
    make -C "$RAYLIB.part/src" -j"$(nproc)" PLATFORM=PLATFORM_DRM GRAPHICS=GRAPHICS_API_OPENGL_ES2 \
        CC="$CLANG $RAYLIB_CC" AR="$AR" >"$CACHE/raylib.log" 2>&1 ||
        { tail -30 "$CACHE/raylib.log"; exit 1; }
    mv "$RAYLIB.part" "$RAYLIB"
fi

make --no-print-directory pi CXX="$CLANGXX $ARM -no-pie --ld-path=$(command -v "$LLD")" RAYLIB="$RAYLIB" SYSROOT="$SYSROOT"

# An ARMv7 object linked in by mistake would only show as a crash on the Pi
arch=$("$READELF" -A build/groovebox-screen | grep -A3 'TagName: CPU_arch$' | sed -n 's/.*Description: //p' | head -1)
case $arch in
"ARM v6"*) ;;
*) echo "build/groovebox-screen is for '$arch', not the Zero W's ARM v6"; exit 1 ;;
esac
echo "build/groovebox-screen: $arch, $(du -h build/groovebox-screen | cut -f1), for $SUITE"

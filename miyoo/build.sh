#!/bin/bash
# Cross-compiles Jammr for the Miyoo Mini / Mini Plus (OnionOS, armhf, glibc 2.28)
# and stages an Onion app folder in dist-miyoo/App/Jammr.
#
# Links against the SDL2 build that OnionOS ships for its PICO-8 standalone
# (XK9274/sdl2_miyoo, ~2.0.20). Point MIYOO_SDL_LIBS at a folder holding
# libSDL2-2.0.so.0, libSDL2_ttf-2.0.so.0, libSDL2_image-2.0.so.0,
# libEGL.so, libjson-c.so.5, libneon.so and libz.so.1, e.g. <SD>/RApp/PICO-8/lib.
#
# Usage (from repo root): MIYOO_SDL_LIBS=/Volumes/SD/RApp/PICO-8/lib ./miyoo/build.sh
set -euo pipefail
export COPYFILE_DISABLE=1

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
LIBS="${MIYOO_SDL_LIBS:?set MIYOO_SDL_LIBS to the folder with the Miyoo SDL2 libraries}"
OUT="$ROOT/dist-miyoo"
APPDIR="$OUT/App/Jammr"
rm -rf "$OUT"
mkdir -p "$APPDIR/lib" "$ROOT/build-miyoo/deps"
for l in libSDL2-2.0.so.0 libSDL2_ttf-2.0.so.0 libSDL2_image-2.0.so.0 libEGL.so libjson-c.so.5 libneon.so libz.so.1; do
  cp -L "$LIBS/$l" "$APPDIR/lib/$l"
done

# Debian buster = glibc 2.28, the same as the Miyoo Mini firmware.
docker run --rm -v "$ROOT":/src -w /src debian:buster bash -c '
  set -e
  echo "deb http://archive.debian.org/debian buster main" > /etc/apt/sources.list
  apt-get -o Acquire::Check-Valid-Until=false update -qq >/dev/null
  DEBIAN_FRONTEND=noninteractive apt-get install -y -qq gcc-arm-linux-gnueabihf libc6-dev-armhf-cross curl ca-certificates >/dev/null
  D=build-miyoo/deps
  if [ ! -f $D/include/SDL2/SDL.h ]; then
    curl -fsSL https://github.com/libsdl-org/SDL/releases/download/release-2.0.20/SDL2-2.0.20.tar.gz -o $D/sdl2.tgz
    curl -fsSL https://github.com/libsdl-org/SDL_ttf/releases/download/release-2.0.15/SDL2_ttf-2.0.15.tar.gz -o $D/ttf.tgz
    mkdir -p $D/include/SDL2 $D/x
    tar xzf $D/sdl2.tgz -C $D/x && tar xzf $D/ttf.tgz -C $D/x
    cp $D/x/SDL2-2.0.20/include/*.h $D/include/SDL2/
    cp $D/x/SDL2_ttf-2.0.15/SDL_ttf.h $D/include/SDL2/
    rm -rf $D/x $D/*.tgz
  fi
  mkdir -p build-miyoo/lib
  cp dist-miyoo/App/Jammr/lib/* build-miyoo/lib/
  ln -sf libSDL2-2.0.so.0 build-miyoo/lib/libSDL2.so
  ln -sf libSDL2_ttf-2.0.so.0 build-miyoo/lib/libSDL2_ttf.so
  arm-linux-gnueabihf-gcc -std=gnu99 -O2 -DNDEBUG -DJAMMR_MIYOO -DJAMMR_KIOSK=0 -D_REENTRANT \
      -marm -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -ffast-math \
      -Isrc -I$D/include/SDL2 src/*.c -o dist-miyoo/App/Jammr/jammr \
      -Lbuild-miyoo/lib -lSDL2 -lSDL2_ttf -lm -lpthread -ldl \
      -Wl,--allow-shlib-undefined -Wl,-rpath,\$ORIGIN/lib
  arm-linux-gnueabihf-strip dist-miyoo/App/Jammr/jammr
  echo "--- needed"; arm-linux-gnueabihf-readelf -d dist-miyoo/App/Jammr/jammr | grep NEEDED
  echo "--- max glibc"; arm-linux-gnueabihf-objdump -T dist-miyoo/App/Jammr/jammr | grep -o "GLIBC_[0-9.]*" | sort -uV | tail -1
'

cp -R "$ROOT/assets" "$APPDIR/assets"
cp "$ROOT/miyoo/launch.sh" "$ROOT/miyoo/config.json" "$APPDIR/"
[ -f "$ROOT/miyoo/icon.png" ] && cp "$ROOT/miyoo/icon.png" "$APPDIR/"
find "$OUT" \( -name '.DS_Store' -o -name '._*' \) -delete
chmod +x "$APPDIR/launch.sh" "$APPDIR/jammr"
echo "Staged $APPDIR  (copy the App/Jammr folder to the SD card's App/ folder)"

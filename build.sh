#!/bin/sh
# Cross-compiles for the Brick (64-bit ARM). Runs inside Debian bookworm on GitHub.
set -e
export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
rm -rf dist && mkdir -p dist/brickplayer
aarch64-linux-gnu-gcc -O2 -Wall -Wextra src/*.c -o dist/brickplayer/brickplayer \
    -I/usr/include/stb $(pkg-config --cflags --libs sdl2) -Wl,-Bstatic -lFLAC -logg -Wl,-Bdynamic -lm
cp port/BrickPlayer.sh dist/
cp THIRD_PARTY.txt dist/brickplayer/
cp /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf /usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf dist/brickplayer/
cp /usr/share/doc/fonts-dejavu-core/copyright dist/brickplayer/LICENSE-DejaVu.txt
cp /usr/share/doc/libflac-dev/copyright dist/brickplayer/LICENSE-libFLAC.txt 2>/dev/null \
    || cp /usr/share/doc/libflac*/copyright dist/brickplayer/LICENSE-libFLAC.txt
(cd dist && zip -r ../BrickPlayer.zip BrickPlayer.sh brickplayer)

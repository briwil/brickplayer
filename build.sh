#!/bin/sh
# Cross-compiles for the Brick (64-bit ARM). Runs inside Debian bookworm on GitHub.
set -e
export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
rm -rf dist && mkdir -p dist/brickplayer
./ffmpeg.sh "$PWD/FFmpeg" "$PWD/ff" --enable-cross-compile --arch=aarch64 --target-os=linux \
    --cross-prefix=aarch64-linux-gnu- >ffmpeg.log 2>&1 || { tail -40 ffmpeg.log; exit 1; }
aarch64-linux-gnu-gcc -O2 -Wall -Wextra src/*.c -o dist/brickplayer/brickplayer \
    -Iff/include -I/usr/include/stb $(pkg-config --cflags sdl2) \
    -Lff/lib -lavformat -lavcodec -lswresample -lavutil \
    $(pkg-config --libs sdl2) -Wl,-Bstatic -lFLAC -logg -Wl,-Bdynamic -lm -lpthread
cp port/BrickPlayer.sh dist/
cp port/record.png port/record2.png port/record3.png port/record_marks.png port/tape.png port/tape_black.png port/hub_l.png port/hub_r.png dist/brickplayer/
cp -r port/headphones dist/brickplayer/
cp THIRD_PARTY.txt dist/brickplayer/
cp /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf /usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf dist/brickplayer/
cp /usr/share/doc/fonts-dejavu-core/copyright dist/brickplayer/LICENSE-DejaVu.txt
cp /usr/share/doc/libflac-dev/copyright dist/brickplayer/LICENSE-libFLAC.txt 2>/dev/null \
    || cp /usr/share/doc/libflac*/copyright dist/brickplayer/LICENSE-libFLAC.txt
cp FFmpeg/COPYING.LGPLv2.1 dist/brickplayer/LICENSE-FFmpeg.txt
(cd dist && zip -r ../BrickPlayer.zip BrickPlayer.sh brickplayer)

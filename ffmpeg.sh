#!/bin/sh
# Builds just the parts of FFmpeg (LGPL) that BrickPlayer needs.
# usage: ffmpeg.sh <ffmpeg source> <install folder> [extra configure options]
set -e
src=$1; out=$2; shift 2
cd "$src"
./configure --prefix="$out" --disable-everything --disable-autodetect --disable-programs --disable-doc \
    --disable-network --disable-avdevice --disable-avfilter --disable-swscale --disable-debug \
    --enable-static --disable-shared --enable-protocol=file --enable-demuxer=flac,mp3,mov \
    --enable-decoder=flac,mp3float,aac,alac --enable-parser=flac,mpegaudio,aac "$@"
make -j"$(nproc)"
make install

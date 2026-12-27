#!/usr/bin/env bash
set -euo pipefail
dir=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"
out=$(cd "$1" && pwd)
cd "$out"
if [[ ! -e ffmpeg/lib/libavformat.a ]]; then
    curl -fsSL --retry 2 -o ffmpeg.tar.xz https://ffmpeg.org/releases/ffmpeg-8.0.1.tar.xz
    echo "05ee0b03119b45c0bdb4df654b96802e909e0a752f72e4fe3794f487229e5a41  ffmpeg.tar.xz" | sha256sum --check
    tar xf ffmpeg.tar.xz
    (
        cd ffmpeg-8.0.1
        ./configure --disable-everything --disable-autodetect --disable-network --disable-programs --disable-doc --disable-debug \
            --disable-x86asm --disable-avdevice --disable-avfilter --disable-swscale --enable-pic --enable-small \
            --enable-demuxer=mp3,ogg,wav,flac,aiff,aac,mov,asf --enable-parser=mpegaudio,flac,vorbis,opus,aac \
            --enable-decoder=mp3float,mp2float,vorbis,opus,flac,aac,wmav1,wmav2,alac,pcm_u8,pcm_s8,pcm_s16le,pcm_s16be,pcm_s24le,pcm_s24be,pcm_s32le,pcm_s32be,pcm_f32le,pcm_f64le,pcm_alaw,pcm_mulaw,adpcm_ima_wav,adpcm_ms \
            --prefix="$out/ffmpeg"
        make -j"${JOBS:-6}" install
    )
fi
g++ -std=c++20 -O3 -Wall -Wextra -fPIC -fvisibility=hidden -shared -pthread -Wl,-z,defs,-z,now,-z,relro,--exclude-libs,ALL \
    -Iffmpeg/include -Lffmpeg/lib "$dir/bridge.cpp" -lavformat -lavcodec -lswresample -lavutil \
    $(pkg-config --cflags --libs sdl3 soundtouch) -Wl,-rpath,'$ORIGIN' -o liblazeraudio.so
cp -L "$(pkg-config --variable=libdir soundtouch)/libSoundTouch.so.2" .
cp ffmpeg-8.0.1/COPYING.LGPLv2.1 .

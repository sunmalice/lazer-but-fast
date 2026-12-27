#!/usr/bin/env bash
set -euo pipefail
dir=$(cd "$(dirname "$0")" && pwd)
cd "$1"
for ext in wav mp3 ogg flac; do
    ffmpeg -loglevel error -y -f lavfi -i 'sine=frequency=750:sample_rate=48000:duration=1' "test.$ext"
done
g++ -std=c++20 -O2 -Wall -Wextra -pthread -Iffmpeg/include -Lffmpeg/lib "$dir/test.cpp" \
    -lavformat -lavcodec -lswresample -lavutil $(pkg-config --cflags --libs sdl3 soundtouch) -o test-audio
./test-audio test.wav test.mp3 test.ogg test.flac

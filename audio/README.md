# Linux audio engine

The Linux x86_64 package uses SDL3 for playback, an audio-only build of [FFmpeg 8.0.1](https://ffmpeg.org/releases/ffmpeg-8.0.1.tar.xz) for decoding and [SoundTouch 2.4.1](https://www.surina.net/soundtouch/) for pitch-preserving tempo changes. FFmpeg and SoundTouch are covered by LGPL 2.1 or later. See COPYING.LGPLv2.1. The source and rebuild instructions for the mixer and the exact FFmpeg configure options are in [audio](https://github.com/sunmalice/lazer-but-fast/tree/master/audio). Run `audio/build.sh dist/audio` with C++20, pkg-config, SDL3 and SoundTouch development files to rebuild or relink. Replace liblazeraudio.so and libSoundTouch.so.2 in the extracted AppImage's usr/bin directory to use a modified build.

The ppy.ManagedBass assemblies remain for binary compatibility with the game's channel, callback and effect declarations. The Linux package removes libbass, libbassmix and libbass_fx. Their calls go to the independent mixer in bridge.cpp. The video decoder retains its own FFmpeg libraries.

## Timing and limitations

SDL requests stereo float output at 48 kHz and a 128-frame period. The driver may choose another period. The song clock follows the source samples estimated to be audible, using timestamps for mixed spans, the SDL stream queue and the device period. The estimate excludes unreported system, Bluetooth and DAC latency. To account for measured additional latency, set `OSU_SDL_AUDIO_EXTRA_MS` to a value from 0 to 100 for one launch. Existing global and beatmap offsets still apply. Avoid compensating for the same latency twice.

The first new hitsound in a callback goes to its earliest available frame. Others preserve their relative request times within that buffer, up to its last frame. Live presses supply their original capture time when they trigger a sample during dispatch. A missed device deadline cannot be recovered by backdating a sound.

With frame diagnostics enabled, each `[AudioTiming]` record includes the selected driver, output estimate, cumulative callback and sample counts, the count of samples placed after the first frame, active track count, first active track's source position and effective speed, and the smoothed percentage of a callback period used by the mixer. Device 0 means silent fallback. The driver field identifies the audio subsystem even in fallback.

This is an experimental desktop implementation. Decoding happens outside the mixer lock, but a full clip is decoded into RAM before use. Long tracks can load more slowly and increase memory use. Decoding is limited to 1 GiB of PCM per clip. The modulation effects are approximations. The compatibility layer implements the calls used by this pinned version of the game. It is not a general-purpose replacement library for other clients or plugins.

Run `audio/test.sh dist/audio` after building to exercise the mixer and decoder against locally generated test signals. This test needs a system ffmpeg executable with WAV, MP3, Vorbis and FLAC encoders.

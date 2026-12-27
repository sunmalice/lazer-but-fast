# Linux audio engine

The Linux x86_64 package uses SDL3 for playback, an audio-only build of [FFmpeg 8.0.1](https://ffmpeg.org/releases/ffmpeg-8.0.1.tar.xz) for decoding and [SoundTouch 2.4.1](https://www.surina.net/soundtouch/) for pitch-preserving tempo changes. FFmpeg and SoundTouch are covered by LGPL 2.1 or later. See COPYING.LGPLv2.1. The source and rebuild instructions for the mixer and the exact FFmpeg configure options are in [audio](https://github.com/sunmalice/lazer-but-fast/tree/master/audio). Run `audio/build.sh dist/audio` with C++20, pkg-config, SDL3 and SoundTouch development files to rebuild or relink. Replace liblazeraudio.so and libSoundTouch.so.2 in the extracted AppImage's usr/bin directory to use a modified build.

The ppy.ManagedBass assemblies remain for binary compatibility with the game's channel, callback and effect declarations. The Linux package removes libbass, libbassmix and libbass_fx. Their calls go to the independent mixer in bridge.cpp. The video decoder retains its own FFmpeg libraries.

## Timing and limitations

SDL requests stereo float output at 48 kHz, with 64 frames on PipeWire and 128 elsewhere. The driver may choose another period. If playback crackles, try `SDL_AUDIO_DEVICE_SAMPLE_FRAMES=128` for one launch. The active SDL audio thread checks for newly queued channels at up to 2,000 Hz.

PipeWire uses a small clock lead calibrated against the previous BASS client. With 64-frame periods, that lead is 2 ms relative to the estimated playout clock. Its prediction is bounded to half a period beyond the latest mixed block. Seeks reset the timing history. Set `OSU_SDL_AUDIO_TIMING=raw` to disable the lead and use the earliest available sample. Other drivers use raw timing.

Live hitsounds use the original input capture time when available. Gameplay updates use the simulation timestamp for ticks, tails and replays when it can be mapped to a recent clock reading. The mixer targets the corresponding song frame in the next writable buffer. Late requests start at the first available frame, preserving their relative spacing within the buffer. This changes neither hit windows nor scoring. Physical output still depends on the device, load and audio route. The client cannot recover a missed deadline or remove silence baked into a sample.

The output estimate uses timestamps for mixed spans, the SDL stream queue and the device period. It excludes unreported system, Bluetooth and DAC latency. To account for measured additional latency, set `OSU_SDL_AUDIO_EXTRA_MS` to a value from 0 to 100 for one launch. Existing global and beatmap offsets still apply. Avoid compensating for the same latency twice.

With frame diagnostics enabled, each `[AudioTiming]` record includes the selected driver, output estimate, timing adjustment (`clock_lead_ms`), cumulative callback and sample counts, the count of samples placed after the first frame, active track count, first active track's source position and effective speed, and the smoothed percentage of a callback period used by the mixer. Device 0 means silent fallback. The driver field identifies the audio subsystem even in fallback.

This is an experimental desktop implementation. Decoding happens outside the mixer lock, but a full clip is decoded into RAM before use. Long tracks can load more slowly and increase memory use. Decoding is limited to 1 GiB of PCM per clip. The modulation effects are approximations. The compatibility layer implements the calls used by this pinned version of the game. It is not a general-purpose replacement library for other clients or plugins.

Run `audio/test.sh dist/audio` after building to exercise the mixer and decoder against locally generated test signals. This test needs a system ffmpeg executable with WAV, MP3, Vorbis and FLAC encoders.

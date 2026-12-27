# Linux audio engine

The Linux x86_64 package uses SDL3 for playback, an audio-only build of [FFmpeg 8.0.1](https://ffmpeg.org/releases/ffmpeg-8.0.1.tar.xz) for decoding and [SoundTouch 2.4.1](https://www.surina.net/soundtouch/) for pitch-preserving tempo changes. FFmpeg and SoundTouch are covered by LGPL 2.1 or later. See COPYING.LGPLv2.1. The source and rebuild instructions for the mixer and the exact FFmpeg configure options are in [audio](https://github.com/sunmalice/lazer-but-fast/tree/master/audio). Run `audio/build.sh dist/audio` with C++20, pkg-config, SDL3 and SoundTouch development files to rebuild or relink. Replace liblazeraudio.so and libSoundTouch.so.2 in the extracted AppImage's usr/bin directory to use a modified build.

The ppy.ManagedBass assemblies remain for binary compatibility with the game's channel, callback and effect declarations. The Linux package removes libbass, libbassmix and libbass_fx. Their calls go to the independent mixer in bridge.cpp. The video decoder retains its own FFmpeg libraries.

## Timing and limitations

SDL requests stereo float output at 48 kHz, with 32 frames on PipeWire and 128 elsewhere. The driver may choose another period. If playback crackles, try `SDL_AUDIO_DEVICE_SAMPLE_FRAMES=64` or `128` for one launch. The active SDL audio thread checks for newly queued channels at up to 2,000 Hz.

For PipeWire, the song clock uses the actual output period, queued audio and the original client's measured residual lead of about 32 frames at 48 kHz (0.67 ms), capped at one period. The clock stops at the last submitted frame if a callback is late. Seeks start a new timeline. Set `OSU_SDL_AUDIO_TIMING=raw` to disable the residual lead. Other drivers use raw timing.

For a comparable measurement, run both clients at the same PipeWire graph quantum. A monitor requesting a smaller buffer can change the graph. Original lazer with BASS 2.4.18.3 measured about 2.0 ms, 3.3 ms and 6.0 ms from native position to the output marker at 64, 128 and 256 frames respectively. This is a local software calibration. Device and display timing can still differ.

Live hitsounds use the original input capture time when available. Gameplay updates use the simulation timestamp for ticks, tails and replays when it can be mapped to a recent clock reading. The mixer targets the corresponding song frame in the next writable buffer. Late requests start at the first available frame, preserving their relative spacing within the buffer. This changes neither hit windows nor scoring. Physical output still depends on the device, load and audio route. The client cannot recover a missed deadline or remove silence baked into a sample.

**Settings → Audio → Hitsound delay** targets the start of one-shot playfield sounds from 0 to 40 ms after the hit. Zero requests the first writable frame. A positive value counts time already spent processing the event and queueing audio toward the target. For example, 15 ms with 3 ms already elapsed leaves 12 ms for the mixer. This setting leaves the song, menu sounds and looping samples alone.

A private build can include a local beatmap calibration profile. [Linux build instructions](https://github.com/sunmalice/lazer-but-fast/blob/master/LINUX.md#offline-beatmap-calibration) describe how to generate or disable it. The profile is optional and ordinary builds contain no map data.

The output estimate uses timestamps for mixed spans, the SDL stream queue and the device period. It excludes unreported system, Bluetooth and DAC latency. To account for measured additional latency, set `OSU_SDL_AUDIO_EXTRA_MS` to a value from 0 to 100 for one launch. Existing global and beatmap offsets still apply. Avoid compensating for the same latency twice.

With frame diagnostics enabled, each `[AudioTiming]` record includes the selected driver, output estimate, timing adjustment (`clock_lead_ms`), cumulative callback and sample counts, the count of samples placed after the first frame, active track count, first active track's source position and effective speed, and the smoothed percentage of a callback period used by the mixer. Device 0 means silent fallback. The driver field identifies the audio subsystem even in fallback.

The game prepares first-hit input and judgement methods during loading and queues confirmed hits before skin animations. In the performance log, `[HitTiming]` reports the number of timed hits, average signed error in beatmap milliseconds and count of late hits for groups of 32 and on exit. Positive means late. The same record shows the current global and effective song offsets, the applied map calibration and hitsound delay setting. These are judgement statistics and settings, separate from physical output latency. Replays are excluded.

## Loading

Long MP3, Vorbis and 16-bit little-endian PCM tracks can begin playing before the entire track is decoded. The loader indexes packets from the game stream and prioritises the requested playback region on a cancellable worker. Playback waits for a complete PCM block without advancing through unavailable samples. This applies to tracks longer than ten seconds with usable timestamps and at most 96 MiB of input. Short clips, waveform analysis, unsupported indexes and other formats use full decoding. Simple PCM16 WAV samples bypass format probing. File access and decoding run outside the mixer lock.

This experimental desktop implementation can still use up to 1 GiB of PCM per clip plus the encoded data during loading. The modulation effects are approximations. The compatibility layer implements the calls used by this pinned version of the game. It is not a general-purpose replacement library for other clients or plugins.

Run `audio/test.sh dist/audio` after building to exercise the mixer and decoder against locally generated test signals. This test needs a system ffmpeg executable with WAV, MP3, Vorbis and FLAC encoders.

# Linux audio engine

The Linux x86_64 package uses SDL3 for playback, an audio-only build of [FFmpeg 8.0.1](https://ffmpeg.org/releases/ffmpeg-8.0.1.tar.xz) for decoding and [SoundTouch 2.4.1](https://www.surina.net/soundtouch/) for pitch-preserving tempo changes. FFmpeg and SoundTouch are covered by LGPL 2.1 or later. See COPYING.LGPLv2.1. The source and rebuild instructions for the mixer and the exact FFmpeg configure options are in [audio](https://github.com/sunmalice/lazer-but-fast/tree/master/audio). Run `audio/build.sh dist/audio` with C++20, pkg-config, SDL3 and SoundTouch development files to rebuild or relink. Replace liblazeraudio.so and libSoundTouch.so.2 in the extracted AppImage's usr/bin directory to use a modified build.

The ppy.ManagedBass assemblies remain for binary compatibility with the game's channel, callback and effect declarations. The Linux package removes libbass, libbassmix and libbass_fx. Their calls go to the independent mixer in bridge.cpp. The video decoder retains its own FFmpeg libraries.

## Timing and limitations

SDL requests stereo float output at 48 kHz, with 64 frames on PipeWire and 128 elsewhere. The driver may choose another period. If playback crackles, try `SDL_AUDIO_DEVICE_SAMPLE_FRAMES=128` for one launch. The active SDL audio thread checks for newly queued channels at up to 2,000 Hz.

The song clock follows the actual output period and audio queued by SDL. It stops at the last submitted frame if a callback is late. Seeks start a new timeline. The client applies the ordinary global, manual and online offsets without an additional clock bias or bundled map corrections.

**Original lazer song buffering** in Audio settings gives the gameplay track a separate stereo queue on PipeWire. In local tests, original lazer's default device request resulted in a 256-frame graph quantum at 48 kHz. A low-latency monitor can change this result. To compare clients, let the output stream choose the graph quantum and verify it with `pw-top`.

The queue targets the largest power of two that fits the original framework device buffer request at the mixer rate. It subtracts the actual SDL device period. For example, with a 10 ms request at 48 kHz and a 64-frame device, the target is 256 frames and 192 frames of gameplay music are buffered separately (4 ms). No queue is added if the device period already meets the target. Audio hardware and other clients can affect the real output timing.

The gameplay clock tracks the song as it enters this queue. The queue shifts the audible song later relative to gameplay without modifying hit windows or input timestamps. It preserves pending audio across pauses, clears on a seek and drains at the end of the song. Menu music and samples bypass it. Toggle the option off before the next play to use the direct stream for both music and hitsounds. `estimated_output_ms` describes the shared output path. Add `song_queue_frames` divided by the logged mixer rate in frames per millisecond for the first-order gameplay music estimate.

Live hitsounds use the original input capture time when available. Gameplay updates use the simulation timestamp for ticks, tails and replays when it can be mapped to a recent clock reading. The mixer targets the corresponding song frame in the next writable buffer. Late requests start at the first available frame, preserving their relative spacing within the buffer. This changes neither hit windows nor scoring. Physical output still depends on the device, load and audio route. The client cannot recover a missed deadline or remove silence baked into a sample.

**Settings → Audio → Hitsound delay** sets the target time for one-shot playfield sounds from 0 to 40 ms after the hit. The default is **24 ms**. Saved values take precedence, including 0 ms for the first writable frame. Resetting the slider restores 24 ms. A positive value counts time already spent processing the event and queueing audio toward the target. For example, a 24 ms target with 3 ms already elapsed leaves 21 ms for the mixer. This setting leaves the song, menu sounds and looping samples alone.

The output estimate uses timestamps for mixed spans, the SDL stream queue and the device period. It excludes unreported system, Bluetooth and DAC latency. To account for measured additional latency, set `OSU_SDL_AUDIO_EXTRA_MS` to a value from 0 to 100 for one launch. Existing global and beatmap offsets still apply. Avoid compensating for the same latency twice.

With frame diagnostics enabled, each `[AudioTiming]` record includes the selected driver, output estimate, cumulative callback and sample counts, the count of samples placed after the first frame, active track count, first active track's source position and effective speed, and the smoothed percentage of a callback period used by the mixer. Device 0 means silent fallback. The driver field identifies the audio subsystem even in fallback.

Compare `window_ms` (elapsed time) with `submitted_ms` (frames accepted by SDL in that window, converted to milliseconds). A positive `shortfall_ms` means the output stream accepted less audio than elapsed time. Small differences near one device period can occur at the reporting boundary. Repeated large shortfalls at normal speed are a sign of output starvation. `failed_writes` counts SDL submission errors since launch. These counters have no effect on the clock.

The game prepares first-hit input and judgement methods during loading and queues confirmed hits before skin animations. In the performance log, `[HitTiming]` reports the number of timed hits, average signed error in beatmap milliseconds and count of late hits for groups of 32 and on exit. Positive means late. The same record shows the current global and effective song offsets, and the hitsound delay setting. These are judgement statistics and settings, separate from physical output latency. Replays are excluded.

## Loading

Long MP3, Vorbis and 16-bit little-endian PCM tracks can begin playing before the entire track is decoded. The loader indexes packets from the game stream and prioritises the requested playback region on a cancellable worker. Playback waits for a complete PCM block without advancing through unavailable samples. This applies to tracks longer than ten seconds with usable timestamps and at most 96 MiB of input. Short clips, waveform analysis, unsupported indexes and other formats use full decoding. Simple PCM16 WAV samples bypass format probing. File access and decoding run outside the mixer lock.

This experimental desktop implementation can still use up to 1 GiB of PCM per clip plus the encoded data during loading. The modulation effects are approximations. The compatibility layer implements the calls used by this pinned version of the game. It is not a general-purpose replacement library for other clients or plugins.

Run `audio/test.sh dist/audio` after building to exercise the mixer and decoder against locally generated test signals. This test needs a system ffmpeg executable with WAV, MP3, Vorbis and FLAC encoders.

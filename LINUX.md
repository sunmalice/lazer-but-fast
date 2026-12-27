# Linux presentation modes

This fork adds a per-process preference for the SDL_GPU Vulkan renderer. It works without an overlay. Use **Basically unlimited** for a 1,000 FPS ceiling or **Uncapped** to let draw and update clocks run freely. The VSync and VSync VRR settings still take precedence.

## Frame limiter and timing

Select **Settings → Graphics → Frame limiter → Uncapped**. The frame limiter shortcut includes the new option. Multithreaded input stays at its normal rate and the window can present multiple frames between input ticks. A zero draw or update limit in the diagnostics means throttling is disabled. Background limits still apply. Uncapping increases CPU and GPU load and power consumption.

**Use timestamped gameplay input** preserves fractions of a millisecond on the live path. The stable input queue still respects event order and clock discontinuities. The legacy score encoder continues to store integer milliseconds, so exported legacy replays may lose sub-millisecond precision. Song interpolation uses original lazer's 80 ms recovery half-life without a separate Linux correction cap. Seeks still resynchronise directly.

The custom package includes an experimental [SDL3 and FFmpeg backend](audio/README.md) with output latency estimation and hitsound scheduling. Look for `Audio output initialised SDL3/FFmpeg` in the runtime log and `[AudioTiming]` next to the frame summaries. The estimated latency is not a hardware loopback measurement.

The mixer requests 32-frame PipeWire buffers and estimates the song position from the output queue. For crackling or dropped audio, try `SDL_AUDIO_DEVICE_SAMPLE_FRAMES=64`. **Settings → Audio → Hitsound delay** defaults to immediate output. An optional [offline calibration profile](#offline-beatmap-calibration) can correct individual maps. See [audio timing](audio/README.md#timing-and-limitations) for driver overrides and limitations.

## Offline beatmap calibration

To test a local map with a consistent rhythmic attack, run the following command using Python 3.11 or newer, NumPy and FFmpeg. Use your own chart and matching audio file. Supply the global offset at calibration time, the server offset before the client's sign flip and the median difference between rendered hitsounds and their judged times on a zero-offset test chart, all in milliseconds.

```bash
python3 tools/calibrate-audio.py chart.osu track.mp3 \
    --global-ms "$global_ms" --online-ms "$server_ms" --response-ms "$response_ms" >> local.tsv
```

The tool checks two window sizes against the beat grid and hit objects across eight sections. It skips uncertain results and shifts outside ±8 ms. An attack peak is only an estimate of musical intent. Review the printed results. Package with `LAZER_AUDIO_PROFILE=/absolute/path/to/local.tsv` in the environment to include the measurements. Leave it unset for normal builds. Keep this file and personalised binaries private. A row contains chart and audio SHA-256 hashes, server offset and the suggested signed map offset, separated by tabs. No audio or scores are stored.

A matching row applies at the per-map offset stage only when the user's manual map offset is zero. Changing the chart, audio file or online offset invalidates that row. **Settings → Audio → Use calibrated beatmap offsets** disables the entire profile when unchecked. The client never writes the measured offsets to the beatmap database. Global offset changes work normally. Unmeasured maps use ordinary lazer timing.

## Editor selections

Ctrl+A selects objects across the entire difficulty. Above 64 objects, the osu! playfield shows a cached overview of selected positions and slider endpoints, with a bounding box for the full selection. Detailed outlines and snap handles follow the playhead. Overlapping markers share a location. The count, clipboard and bulk edits use the complete selection.

Ctrl+C copies an independent snapshot of authored object data in all four built-in rulesets. Each paste creates new objects. Unknown types use the previous JSON format. The operating system clipboard still receives the formatted timestamp. Pasting large groups can still pause the editor while it rebuilds the beatmap.

## Run the AppImage

The AppImage built by [the packaging script](tools/package-linux.sh) requests Immediate first on Linux. It uses the same data directory and settings as lazer-but-fast. Close any running client first.

```bash
./lazer-but-fast-immediate-x86_64.AppImage
```

Immediate can reduce waiting for a refresh and may allow tearing. Actual FPS depends on the driver, compositor and workload. To compare the original Linux behavior in a separate launch, run

```bash
OSU_SDLGPU_PRESENT_MODE=mailbox ./lazer-but-fast-immediate-x86_64.AppImage
```

| Environment value | Order with VSync off on Linux |
| --- | --- |
| `immediate` | Immediate → Mailbox → VSync |
| `mailbox` or `auto` | Mailbox → Immediate → VSync |

The framework by itself keeps the original platform defaults. The Linux AppImage launcher supplies `immediate` when the variable is missing or empty. Unknown values fall back to the platform default. Selection skips unsupported modes and retries if SDL rejects a mode.

Check the latest runtime log after launching with Unlimited. The `SDL_GPU present mode` line reports the mode accepted by SDL. The separate `Present Immediate` and `Present Mailbox` flags report availability. If VSync is already active at startup, SDL keeps its initial VSync setting and no switch is logged.

```bash
grep -F 'SDL_GPU present mode:' "$(ls -t "${XDG_DATA_HOME:-$HOME/.local/share}"/osu/logs/*.runtime.log | head -n 1)"
```

## Frame timing diagnostics

Append `--diagnostics` to the packaging command below to enable summaries by default. You can also set `OSU_FRAME_TIMINGS=1` for a single launch of a regular build with patch 0028. Set `OSU_FRAME_TIMINGS=0` to disable measurements. Both builds use the same presentation settings.

Play a map for 20–30 seconds with the game in focus. Each summary covers about two seconds ending at its UTC log timestamp. To read recent reports, run

```bash
logs="${XDG_DATA_HOME:-$HOME/.local/share}/osu/logs"
latest=$(ls -t "$logs"/*.performance.log | head -n 1)
grep -F '[FrameTiming]' "$latest" | tail -15
```

Match the timestamps with `StartGameplayClock` and `StopGameplayClock` in the same session's runtime log. Prefer intervals fully inside gameplay with `active_pct=100`. Startup, pauses, focus changes and menus can distort the measurements. The summaries contain timing, renderer and configuration data only.

| Fields | Interpretation |
| --- | --- |
| `mode`, `sync`, `threads`, `frames_in_flight`, `*_limit` | Mode accepted by SDL, in-game settings, effective queue depth limit and clock targets in Hz at the end of the sample. |
| `update_hz`, `draw_hz`, `window_hz`, `submit_hz` | Completed game updates, recorded draws, window ticks and submitted onscreen frames per second. The monitor may display fewer frames. |
| `frame_ms`, `p95_ms`, `p99_ms`, `max_ms` | Time span per submission and gaps between submissions. Percentiles use 0.05 ms bins capped at 100 ms. The maximum is uncapped. Zero means no samples if the corresponding count is zero. |
| `update_ms`, `update_sleep_ms`, `wait_update_ms` | Update work and clock sleep per update, plus time the draw thread waits for a new update buffer per successful draw. Misses are separate. |
| `record_ms`, `wait_fence_ms`, `wait_window_ms`, `draw_sleep_ms` | Time per draw spent recording, waiting for GPU queue space, waiting for the window to present, and sleeping under the draw limiter. Single-threaded mode performs presentation inline. |
| `handoff_ms`, `acquire_ms`, `encode_ms`, `submit_ms`, `cmds` | Delay from a ready frame to its first window-thread attempt, then averages for successful acquisition, preparing commands, submitting to SDL and number of draw commands. |
| `no_update`, `queue_full`, `no_image`, `acquire_errors`, `hidden` | Counts of missed update buffers, full queue retries, unavailable swapchain images, SDL acquisition failures and hidden-window cases. |
| `*_total_ms` | Time across the entire sample for missed update waits, deferred presentation sleeps, window pacing sleeps and managed GC pauses. |

All durations are elapsed wall time. Worker threads run concurrently and the window measurements overlap with `wait_window_ms`. Avoid summing them. A high `submit_ms` can include driver blocking. These measurements do not directly time GPU execution.

## Build from this fork

Use a fresh scratch directory on Linux x86_64. Install Git, the .NET 10 SDK, Bash, GNU coreutils, sed, squashfs-tools with Zstandard, curl, xz, make, g++ with C++20 support, pkg-config, SDL3 and SoundTouch development files. The decoder tests also require the ffmpeg command. Start in the root of this fork with the original [2026.1223.1-lazer-fast AppImage](https://github.com/shavitush/lazer-but-fast/releases/tag/2026.1223.1-lazer-fast).

```bash
set -eu
base="$HOME/Downloads/lazer-but-fast-x86_64.AppImage"
mkdir dist
git clone --filter=blob:none --no-checkout https://github.com/ppy/osu-framework.git dist/fw
git -C dist/fw checkout --detach 5b63f685ccf45aaecb2bbd89d49f702ac2ffe022
git -C dist/fw am "$PWD"/patches/osu-framework/*.patch
git clone --filter=blob:none --no-checkout https://github.com/ppy/osu.git dist/game
git -C dist/game checkout --detach fbbb469a0f91864804a1bd2b1f39a03b020a8add
git -C dist/game am "$PWD"/patches/osu/*.patch
(cd dist && ../tools/prepare-game-linux.sh "$base")
audio/build.sh dist/audio
audio/test.sh dist/audio
(
    cd dist/fw
    project=osu.Framework.Tests/osu.Framework.Tests.csproj
    dotnet build "$project" -c Release -p:ContinuousIntegrationBuild=true
    out=osu.Framework.Tests/bin/Release/net10.0
    cp ../audio/liblazeraudio.so ../audio/libSoundTouch.so.2 "$out"
    cp ../base/usr/bin/libSDL3.so "$out/libSDL3.so.0"
    SDL_AUDIO_DRIVER=dummy dotnet test "$project" -c Release --no-build \
        --filter 'FullyQualifiedName~FrameLimitsTest|FullyQualifiedName~InterpolatingFramedClockTest|FullyQualifiedName~FrameTimingsTest|FullyQualifiedName~SdlGpuPresentModeTest|FullyQualifiedName~Graphics.RendererTest|FullyQualifiedName~TestSdlGpuShaderStageLinkage|FullyQualifiedName~TrackBassTest|FullyQualifiedName~SampleBassTest|FullyQualifiedName~BassAudioMixerTest|FullyQualifiedName~SampleBassInitTest'
)
(
    targets="$PWD/tools/rulesets-linux.targets"
    cd dist/game
    dotnet build osu.Game/osu.Game.csproj -c Release -p:ContinuousIntegrationBuild=true
    for rule in Osu Catch Taiko Mania; do
        project="osu.Game.Rulesets.$rule/osu.Game.Rulesets.$rule.csproj"
        dotnet restore "$project"
        dotnet build "$project" -c Release -m:1 --no-restore --no-dependencies \
            -p:CustomAfterMicrosoftCommonTargets="$targets" -p:ContinuousIntegrationBuild=true
    done
)
tools/package-linux.sh "$base" dist/fw/osu.Framework/bin/Release/net10.0 \
    dist/game/osu.Game/bin/Release/net10.0 dist/audio \
    dist/lazer-but-fast-immediate-x86_64.AppImage --diagnostics
```

The preparation helper modifies the scratch game project to reference the patched framework and the matching resource assembly from the original client. The packaging helper checks the release hash, replaces the framework, game and four built-in ruleset assemblies, swaps the native audio libraries, preserves the upstream SDL build and verifies the embedded binaries. Build on a system with a compatible glibc and libstdc++ baseline for the target machine.

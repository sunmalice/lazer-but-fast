# Linux presentation modes

This fork adds a per-process preference for the SDL_GPU Vulkan renderer. It works without an overlay. Use **Unlimited** in the game's frame limiter for comparisons. The VSync and VSync VRR settings still take precedence.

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

Use Linux x86_64, Git, the .NET 10 SDK, Bash, GNU coreutils, sed, and squashfs-tools with Zstandard support. Download the original Linux x86_64 AppImage from [shavitush's 2026.1223.1-lazer-fast release](https://github.com/shavitush/lazer-but-fast/releases/tag/2026.1223.1-lazer-fast). Keep that file unmodified. Run the following commands from the root of this fork, adjusting the path to the original AppImage as needed.

```bash
set -e
base="$HOME/Downloads/lazer-but-fast-x86_64.AppImage"
mkdir -p dist
git clone --filter=blob:none --no-checkout https://github.com/ppy/osu-framework.git dist/framework
git -C dist/framework checkout --detach 5b63f685ccf45aaecb2bbd89d49f702ac2ffe022
git -C dist/framework am "$PWD"/patches/osu-framework/*.patch
(
    cd dist/framework
    dotnet test osu.Framework.Tests/osu.Framework.Tests.csproj -c Release \
        -p:ContinuousIntegrationBuild=true \
        --filter 'FullyQualifiedName~FrameTimingsTest|FullyQualifiedName~SdlGpuPresentModeTest|FullyQualifiedName~Graphics.RendererTest|FullyQualifiedName~TestSdlGpuShaderStageLinkage'
)
tools/package-linux.sh "$base" dist/framework/osu.Framework/bin/Release/net10.0 \
    dist/lazer-but-fast-immediate-x86_64.AppImage
```

The script verifies the upstream SHA-256, preserves the AppImage runtime, game binaries, native libraries and licenses, replaces the compiled framework with its matching symbols and XML documentation, and updates the launcher and desktop name. It verifies the embedded framework against the build output. The resulting AppImage is an unofficial build.

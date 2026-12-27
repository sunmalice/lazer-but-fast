# lazer-but-fast

This is an unofficial patchset and proof-of-concept build for osu!lazer. It is not affiliated with, endorsed by, or supported by ppy Pty Ltd. Unofficial builds cannot submit scores to official osu! leaderboards.

## Linux performance and audio

[Download the latest Linux x86_64 AppImage](https://github.com/sunmalice/lazer-but-fast/releases/latest/download/lazer-but-fast-x86_64.AppImage) · [Release notes and system requirements](https://github.com/sunmalice/lazer-but-fast/releases/latest)

**Settings → Audio → Hitsound delay** defaults to 24 ms. Updating preserves your saved delay. Select 0 ms for immediate hitsounds.

Select **Graphics → Frame limiter → Uncapped** to lift the 1,000 FPS limit. The previous **Basically unlimited** option keeps its ceiling. The [Linux audio engine](audio/README.md) uses SDL3, FFmpeg and SoundTouch. This fork also adds `OSU_SDLGPU_PRESENT_MODE` for Linux Vulkan. The custom AppImage prefers Immediate when VSync is off. You can compare Mailbox without installing MangoHud. See [Linux launch and build instructions](LINUX.md).

[Original upstream downloads for Windows, Linux and macOS](https://github.com/shavitush/lazer-but-fast/releases/latest) use the upstream renderer settings.

A patchset for osu!lazer (framework and osu) to significantly improve performance in both latency and throughput.  
They replace the old OpenGL/Vulkan/D3D renderers with new SDL_GPU based renderers (D3D12/Vulkan/Metal), cut allocations and garbage collection pauses, lower input latency, increases input polling accuracy/reliability, and eliminate stutters (even in the song select carousel!); you'll even see **massive** improvements on complex maps (think Aspire), and storyboard rendering. osu!mania also sees *incredible* improvements for more intense charts.  
[Many of the patches can be toggled in real-time via the settings menu.](https://i.imgur.com/wCbW01s.png) I highly recommend toggling them on and off to see if you can isolate what exactly improves your osu!lazer experience. Do note that many of the patches *cannot be toggled*, so you should do an ABX test vs. upstream osu!lazer if you don't feel the difference toggling them here.

## Motivation

Players were complaining that osu!lazer runs *poorly* vs. osu!stable. Constant stutters, the cursor "feels heavy", low FPS, increased input lag, and other issues. Was it all in their heads? Probably not. But it also depends on their setup, their settings, their GPU vendor, their operating system, their chosen renderer... etc. The intent here is to fix these issues in osu!lazer so that it's *at least* as performant as osu!stable, and to actually beat it.

## Disclaimers

The patches were AI-assisted, including profiling via a benchmarking harness, debugging, the brainstorming, and the implementations themselves.  
osu! doesn't accept contributions at the moment; so this patchset cannot be merged upstream anyway.  
That however, isn't to discredit the benefit of the patches here. They still do work, target real issues in the game and they're valid.  
If osu! opens to external contributors again, you're more than welcome to pick a patch (or many patches) then reimplement the ideas behind them & submit upstream.

peppy is heavily against downstream forks/patches using the osu! name trademark, especially if there's any AI use, even if there's no profit to be made. So this project is just named "lazer-but-fast" and it also includes a patch to remove the osu! branding from the game entirely. The prebuilt release is copyright-compliant, includes all licenses, and excludes every asset that is problematic. If there's any issue with any of the bundled assets being used, let me know instead of sending a DMCA request and I'll remove the problematic assets & replace them with free variants.

## Applying

Based on:

- [`osu-framework`](https://github.com/ppy/osu-framework/tree/5b63f685ccf45aaecb2bbd89d49f702ac2ffe022) at `5b63f685c`
- [`osu`](https://github.com/ppy/osu/tree/fbbb469a0f91864804a1bd2b1f39a03b020a8add) at `fbbb469a0f`
- [`SDL`](https://github.com/libsdl-org/SDL/tree/b733aef37d2f4f48d201a2a98603160dde8b797e) at `b733aef37d`

You might need to resolve conflicts if based on other commits.

Run:

```bash
git -C /path/to/repo am patches/repo/*.patch
```

And build normally (instructions in the osu! repo). You may skip the `0020-copyright.patch` patch if you want to retain the osu! branding and the font replacements; but I've opted in to replace them in the prebuilt distribution due to copyright reasons.

## Benchmarks

### Gameplay

Benched for 15 seconds.

| Ruleset | Steady allocations | Map-start allocations | Map-start GCs | Steady vertex buffer overflows |
| --- | --- | --- | --- | --- |
| osu | 3.1 to 1.5 MB/s | 126 to 56 MB | 8 to 4 | 839 to 0 |
| taiko | 2.9 to 1.9 MB/s | 115 to 54 MB | 8 to 4 | 0 to 0 |
| catch | 11.2 to 1.5 MB/s | 123 to 49 MB | 7 to 4 | 0 to 0 |
| mania | 2.0 to 1.7 MB/s | 130 to 57 MB | 9 to 4 | 9,221 to 3 |

(yes, it was THAT bad)

### Song Select

Benched on my own setup (107k maps) for 15 seconds. "Scrub" refers to right-clicking in the screen and dragging around.

- No stutters/stalls/GC pauses when hitting F2/random.
- Scrub FPS increased from 323 to 1001 on the Update thread and from 307 to 991 on the Draw thread.
- Scrub allocs decreased from 1,122 MB to 24 MB.
- Peak alive panels in the song select container dropped from 2,478 to 20.

### Renderer (SDL_GPU vs. Veldrid)

Benched on Linux (AMD RADV/unlimited/multi-threaded) with the other patches as the baseline vs SDL_GPU/Vulkan, using SDL3 window thread swapchain presentation:

| Scene | GLRenderer/OpenGL | Veldrid/OpenGL | Veldrid/Vulkan | Deferred/Vulkan | SDL_GPU/Vulkan |
| --- | --- | --- | --- | --- | --- |
| `ui-stress` | 2,334 FPS (1,319 1% low) | 1,742 FPS (1,111 1% low) | 1,836 FPS (1,589 1% low) | 1,913 FPS (1,707 1% low) | **3,034 FPS (1,978 1% low)** |
| `osu-gameplay` | 2,447 FPS (1,277 1% low) | 1,264 FPS (593 1% low) | 1,536 FPS (816 1% low) | 2,016 FPS (631 1% low) | **3,675 FPS (2,202 1% low)** |
| `mania-gameplay` | 1,803 FPS (1,146 1% low) | 743 FPS (456 1% low) | 907 FPS (524 1% low) | 2,169 P50 (311 1% low) | **2,600 FPS (1,561 1% low)** |

As in, all other patches from the patchset are enabled *except* for the renderer. You can expect significantly worse 1% lows across the UI, and gameplay across all rulesets (especially mania) on upstream lazer; and even more so if you're on Windows.

SDL_GPU/Vulkan beats the fastest Veldrid renderer by 30%-50% on mean FPS and 36%-72% on 1% lows. It also beats Veldrid Vulkan by 65%-187% on mean FPS.

Renderers:

- Windows: Direct3D 12 (now default) and Vulkan
- Linux: Vulkan
- macOS: Metal (now default) and Vulkan (MoltenVK)

## Patches

Every measured number came from my setup, during my profiling while running the benches mentioned before.

### osu-framework

- [0001](patches/osu-framework/0001-prioritize-pointer-input.patch) Run pointer handlers before keyboard handlers so cursor input does not wait behind queued keyboard events.
- [0002](patches/osu-framework/0002-coalesce-mouse-motion.patch) Coalesce consecutive absolute mouse moves in a single tick to avoid redundant `OnMouseMove` calls and allocations at high polling rates.
- [0003](patches/osu-framework/0003-skip-external-cursor-warp.patch) Ignore external OS cursor warps in relative mouse mode so third-party tools cannot cause cursor jump frames.
- [0004](patches/osu-framework/0004-triplebuffer-bounded-spin.patch) Cap `TripleBuffer` spin-wait at 2 ms before falling back to `Monitor.Wait` to cut idle consumer CPU spin about 8x under frame caps.
- [0005](patches/osu-framework/0005-pause-bass-device-polling.patch) Pause 1 Hz BASS device polling during gameplay to prevent periodic audio-thread stalls in CoreAudio and WASAPI.
- [0006](patches/osu-framework/0006-throttle-bass-amplitude.patch) Throttle BASS amplitude and FFT queries to 60 Hz to cut audio-thread BASS calls about 17x at 1000 Hz.
- [0007](patches/osu-framework/0007-skip-flushing-stream-fsync.patch) Skip synchronous `FlushFileBuffers` and `fsync` on `FlushingStream` disposal to avoid roughly 5 ms disk stalls when saving small files, while keeping forced disk flushes enabled for `Logger` so crash logs survive hard resets.
- [0008](patches/osu-framework/0008-buttonstates-zero-alloc.patch) Add a zero-allocation fast path in `ButtonStates.EnumerateDifference` to eliminate per-tick input diff allocations.
- [0009](patches/osu-framework/0009-singlethread-post-swap-sleep.patch) Sleep after buffer swap in `SingleThread` mode to cut input-to-present latency by nearly one frame under a frame cap.
- [0010](patches/osu-framework/0010-path-draw-node-batch-size.patch) Shrink the initial `PathDrawNode` quad batch from 9,000 to 512 quads so it drops from an 864 KB LOH allocation to 49 KB on the SOH.
- [0011](patches/osu-framework/0011-bind-global-uniforms-once.patch) Bind `g_GlobalUniforms` once per frame instead of on every draw call to drop hundreds of redundant uniform bindings per frame.
- [0012](patches/osu-framework/0012-transformable-struct-enum.patch) Return a struct enumerator when querying transforms by target member so enumerator boxing stops allocating about 21 MB in catch.
- [0013](patches/osu-framework/0013-flowcontainer-no-linq.patch) Replace LINQ sorting and iterator yields in `FlowContainer` with array sorting and loops to cut catch layout CPU about 3.6x and save about 51 MB of allocations.
- [0014](patches/osu-framework/0014-keybinding-queue-append.patch) Append prioritised `KeyBindingContainer` instances after child traversal instead of doing O(N) list removals while building the positional input queue.
- [0015](patches/osu-framework/0015-input-queue-reuse.patch) Reuse the positional input queue list and skip hover diffs when the cursor has not moved to remove per-frame input allocations and idle hover work.
- [0016](patches/osu-framework/0016-drawable-layout-bitmask.patch) Pack built-in `Drawable` layout flags into a bitmask to save 560 bytes per drawable and speed up creation and invalidation.
- [0017](patches/osu-framework/0017-composite-invalidation-loop.patch) Split non-`DrawSize` child invalidation into its own loop so colour and alpha changes skip per-child relative-size checks.
- [0018](patches/osu-framework/0018-drawable-override-flags.patch) Cache per-type virtual override flags on `Drawable` to eliminate `UpdateSubTreeMasking` hotspots in osu, taiko, and mania.
- [0019](patches/osu-framework/0019-drawnode-generation-fastpath.patch) Streamline `GenerateDrawNodeSubtree` and skip matrix scale math on unmasked drawables to lower per-frame draw-node generation cost.
- [0020](patches/osu-framework/0020-bass-mixer-no-pause-flush.patch) Skip flushing the shared BASS mixer when pausing one channel while others play to prevent buffer resets, audio pops, and refill latency.
- [0021](patches/osu-framework/0021-stbi-direct-texture-upload.patch) Upload STBI-decoded textures directly instead of copying into `Image<Rgba32>`, which skips an 8.3 MB managed copy at 1080p or 33.2 MB at 4K per texture.
- [0022](patches/osu-framework/0022-async-buffer-native-memory.patch) Store streamed audio blocks in `NativeMemory`, count loaded blocks in O(1), and wake readers with `Monitor` to remove about 10 MB of map-start allocations and cut streaming CPU cost.
- [0023](patches/osu-framework/0023-sdl-gpu-renderer.patch) Replace Veldrid, OpenGL, and Deferred renderers with `SdlGpuRenderer` across Windows (Direct3D 12 and Vulkan), Linux (Vulkan), and macOS (Metal and Vulkan via MoltenVK). Uses mapped vertex streaming, 64-byte draw records with precomputed dirty flags, head/tail global uniform splitting, 512-byte offset and 256-byte row-pitch aligned texture uploads in separate upload/mipmap command buffers with idle upload buffer trimming, auto-mipmap chains capped at `IRenderer.MAX_MIPMAP_LEVELS + 1`, `Immediate` present preference on Windows (with `DXGI_PRESENT_ALLOW_TEARING` and 2 frames in flight on D3D12) and `Mailbox` on Linux when VSync is off, shaderc SPIR-V compilation with `SDL_shadercross` DXIL/MSL cross-compilation and D3D12 stage output specialization, non-blocking window-thread swapchain acquisition with draw-thread `SDL_QueryGPUFence` pacing and `MsgWaitForMultipleObjects` Windows message pumping, removes the Windows borderless +1 px width hack, and unsets Vulkan as experimental on all platforms.
- [0024](patches/osu-framework/0024-skip-disposed-track-prescan.patch) Check disposal state in `TrackBass` queued actions so tracks replaced during fast Song Select scrolling skip `BassFlags.Prescan` and `SeekAsync` work on the audio thread.
- [0025](patches/osu-framework/0025-bulk-textured-quad-rendering.patch) Add `TexturedQuad2D` and `IRenderer.DrawTexturedQuads` for submitting contiguous runs of screen-space quads sharing a texture, shader, and blend state, with an `SdlGpuRenderer` fast path using 8 MiB vertex chunks and 32-quad stack-staged tiles copied sequentially into mapped transfer memory.
- [0026](patches/osu-framework/0026-timestamped-input-events.patch) Capture hardware event timestamps in SDL3 (converting `SDL_GetTicksNS` to `Stopwatch` ticks), SDL2, `WindowsMouseHandler`, and all `InputHandler` queues with atomic monotonic clamping, propagate `Timestamp` through `InputState`, `UIEvent`, `InputManager`, and `PassThroughInputManager`, and drain pending events across handlers in chronological order when `UseTimestampedInput` is enabled.
- [0027](patches/osu-framework/0027-linux-present-mode.patch) Allow a per-launch Linux presentation preference, fall back to supported modes, and log the mode SDL accepted.
- [0028](patches/osu-framework/0028-frame-timings.patch) Log optional two-second summaries of game updates, drawing, GPU waits, window scheduling and SDL submission. See [frame timing diagnostics](LINUX.md#frame-timing-diagnostics).
- [0029](patches/osu-framework/0029-uncapped-frame-limiter.patch) Add Uncapped and allow multiple presentations within one input tick.
- [0030](patches/osu-framework/0030-reuse-completed-gpu-fences.patch) Defer fence queries until needed and share their completion state across the draw and presentation threads.
- [0031](patches/osu-framework/0031-clock-steering.patch) Bound small drift corrections on interpolated clocks.
- [0032](patches/osu-framework/0032-linux-sdl-audio.patch) Connect the audio thread, sample scheduling, song clock and diagnostic logs to the bundled SDL3 engine.
- [0033](patches/osu-framework/0033-sdl-audio-update-rate.patch) Reduce the wait for newly queued samples on the active SDL audio thread.
- [0034](patches/osu-framework/0034-direct-sdl-file-input.patch) Avoid redundant file buffering while indexing SDL tracks.
- [0035](patches/osu-framework/0035-sdl-sample-deadlines.patch) Pass the selected hitsound target and input capture time to the mixer.
- [0036](patches/osu-framework/0036-gameplay-music-buffer.patch) Share the original device buffer request with the SDL gameplay track.

### SDL

- [0001](patches/sdl/0001-d3d12-reserve-gpu-descriptors.patch) Reserve full graphics and compute descriptor counts before writing D3D12 GPU descriptors, switch both heaps together on rollover, and mark all root descriptor tables dirty so rollover never overflows or leaves stale tables (`libsdl-org/SDL#16369`). Bundled into the prebuilt Windows `SDL3.dll`.
- [0002](patches/sdl/0002-d3d12-unlock-submit-lock-on-error.patch) Unlock D3D12 `submitLock` on command list close and fence wait errors so a D3D12 driver error or device reset cannot permanently deadlock subsequent submits. Bundled into the prebuilt Windows `SDL3.dll`.

### osu

- [0001](patches/osu/0001-slider-skip-recycle-path.patch) Skip `RecyclePath` when a pooled slider is killed since reuse rebuilds the path anyway, which saves about 1.2 KB of churn and teardown work per slider.
- [0002](patches/osu/0002-cursortrail-ring-delta.patch) Track live cursor trail parts in a ring window and delta-copy them to the draw node to cut `TrailDrawNode` CPU time nearly in half.
- [0003](patches/osu/0003-cursortrail-skip-blank.patch) Skip cursor trail updates and draws when a legacy skin uses a tiny blank trail texture.
- [0004](patches/osu/0004-gameplay-clock-before-input.patch) Advance the gameplay clock before handling live input each frame to remove 1 frame of early input timestamp bias.
- [0005](patches/osu/0005-nonblocking-preplay-gc.patch) Run a non-blocking Gen0 GC before play and exit `LowLatency` while paused to eliminate a 74 ms freeze when starting a map.
- [0006](patches/osu/0006-performance-settings-ui.patch) Add the Performance settings section and config bindings for all toggles without adding steady-state gameplay cost.
- [0007](patches/osu/0007-hit-error-meter-no-linq.patch) Insert new `ColourHitErrorMeter` shapes by layout position instead of reversing with LINQ to cut per-hit allocations and layout time.
- [0008](patches/osu/0008-cancel-expired-panel-loads.patch) Cancel pending background and star-rating loads when carousel panels leave view so fast scrolling stops wasting CPU on offscreen beatmaps.
- [0009](patches/osu/0009-slice-panel-backgrounds.patch) Slice only the visible centre strip of panel backgrounds and cap width at 1024 px to shrink copies about 3.6x and GPU uploads 3.5x at 1080p or 14x at 4K.
- [0010](patches/osu/0010-async-preview-track-seek.patch) Seek preview tracks off the update thread, skip stale preview continuations, and immediately dispose superseded unloaded tracks in `MusicController` to remove roughly 15 ms freezes and audio-thread prescan storms when switching songs in Song Select.
- [0011](patches/osu/0011-music-controller-no-scan.patch) Return `TrackChangeDirection.Next` directly instead of running two full Realm beatmap-set scans on fallback track changes.
- [0012](patches/osu/0012-songselect-realm-check.patch) Check beatmap existence in Realm directly instead of invalidating `WorkingBeatmap`, which saves a full beatmap reload and about 1.5 MB per Song Select entry.
- [0013](patches/osu/0013-songselect-grid-dimensions.patch) Rebuild Song Select `ColumnDimensions` only when the widescreen bonus changes to stop per-frame grid reallocations.
- [0014](patches/osu/0014-defer-closed-menu-reads.patch) Defer `FooterButtonOptions` and closed `CollectionDropdown` Realm reads until opened so selection changes skip 20 collection MD5 scans.
- [0015](patches/osu/0015-cache-rulesets-lazy-stats.patch) Cache `Ruleset` instances, skip empty-mod updates, and build `tinyStatisticsGrid` lazily to remove repeated allocations and hidden UI work on selection changes.
- [0016](patches/osu/0016-carousel-instant-recycle.patch) Recycle offscreen and absolute-scrolling carousel panels immediately and remove `updateDisplayedRange` closures to cut peak alive panels from 2,478 to 20 and save 114 MB over 8 s of scrubbing.
- [0017](patches/osu/0017-panel-pooling-no-transforms.patch) Pool panel spread drawables and ruleset icons, skip zero-duration transforms, replace 50 ms background `Scheduler` tasks, cache status pill labels, and skip all-visible `HashSet` allocations; with 0016 this takes 8 s right-mouse scroll from 323 to 1001 FPS, 1,122 MB to 24 MB allocated, and 67 to 2 GC pauses.
- [0018](patches/osu/0018-timed-difficulty-cache.patch) Add a 4-entry LRU cache to `BeatmapDifficultyCache.GetTimedDifficultyAttributesAsync` that invalidates on edits, which cuts 4 quick retries from 863 MB to 78 MB and eliminates GC pauses after gameplay resumes.
- [0019](patches/osu/0019-sdl-gpu-and-vulkan-support.patch) Enable Vulkan unconditionally in the renderer settings dropdown across all platforms, remove obsolete Windows OpenGL NVAPI hooks, and switch game vertices off legacy OpenGL ES30 attributes.
- [0020](patches/osu/0020-copyright.patch) Replace commercial Torus and Venera fonts with SIL OFL 1.1 Outfit, Plus Jakarta Sans, and Orbitron atlases, replace osu! logos and desktop icons with a generic lavender "lazer" logo, rename the desktop binary and visible UI branding to lazer, and remove ppy's Discord Rich Presence client ID.
- [0021](patches/osu/0021-playfield-hitsamples-and-tick-culling.patch) Move one-shot hit samples into a shared `PlayfieldHitSamplePlayer`, cull off-screen slider tick visuals with deferred transforms and O(1) chronological judging in `SliderTickContainer`, cull off-screen osu! judgement visuals, attach above-hit-object judgement proxies only while active, use dictionary lookup in `JudgementContainer`, prune input propagation on ticks and judgements, size slider pools by peak concurrency, and skip empty `FollowCircle` slider-break transform sequences; on beatmap 1257904 (`01:53` to `02:02`), this lifts minimum Update FPS from 162.9 to 3,595.4 without Autoplay and from 115.7 to 2,087.3 with Autoplay.
- [0022](patches/osu/0022-compiled-storyboard-rendering.patch) Compile contiguous runs of storyboard sprites and animations into immutable flat timelines with folded constants and loops, sorted lifetime events, and terminal invisible-tail retirement in `StoryboardTimeline`, evaluate active batches on persistent zero-allocation workers in `CompiledStoryboardSpriteBatch` with pre-sized draw-thread buffers, and submit coalesced texture and blend runs via `IRenderer.DrawTexturedQuads`; on beatmap 1006822 (77,011 storyboard elements, `02:43` to `03:12`), this cuts load time from 3,229 ms to 889 ms, lifts peak-section average FPS from 95.8 to 6,747.5 Update and 1,501.7 Draw (7,832.9 Draw on the retired `03:12` to `03:18` tail), and cuts Gen1 pauses from 12 to 1.
- [0023](patches/osu/0023-timestamped-input-events.patch) Anchor wall-clock `Stopwatch` ticks to beatmap time in `FramedBeatmapClock`, step `FrameStabilityContainer` and `RulesetInputManager` through queued timestamped inputs on the integer millisecond grid so hit timing stays independent of frame rate and stalls, guard `DrawableHoldNote.OnReleased` for same-frame press and release sequences, and expose the `Timestamped input` toggle (enabled by default) in the Performance settings section.
- [0024](patches/osu/0024-mania-hold-note-optimizations.patch) Flatten `DrawableHoldNote` container hierarchy with cached layout geometry and lazy sliding samples, disable non-positional input traversal on `DrawableHoldNoteHead` and `DrawableHoldNoteTail`, consolidate `LegacyBodyPiece` and `LegacyNotePiece` animations onto shared `Column` hold lights, replace LINQ lookups in `OrderedHitPolicy` with allocation-free `HitObjectContainer` helpers, and cache current-time positions and interval indices in `SequentialScrollAlgorithm`.
- [0025](patches/osu/0025-fractional-input-and-clock.patch) Keep fractional input times instead of rounding live presses and releases to milliseconds. Steer the Linux song clock toward the estimated output position.
- [0026](patches/osu/0026-schedule-live-hitsounds.patch) Pass input capture timestamps to the mixer during live input dispatch.
- [0027](patches/osu/0027-virtualise-large-editor-selections.patch) Keep bulk selections in the editor model while recycling offscreen visuals.
- [0028](patches/osu/0028-schedule-gameplay-samples.patch) Carry gameplay step timestamps to the mixer for sounds triggered during updates.
- [0029](patches/osu/0029-prepare-first-hit.patch) Prepare the first-hit code path during load, queue audio before skin animations and log grouped hit errors.
- [0030](patches/osu/0030-editor-clipboard-and-overview.patch) Copy authored hit objects directly and retain selection bounds and markers across the map.
- [0031](patches/osu/0031-restore-song-clock-recovery.patch) Use the original song clock recovery curve alongside timestamped input and SDL sample scheduling.
- [0032](patches/osu/0032-audio-alignment.patch) Separate playfield hitsound delay from song timing and report effective offsets.
- [0033](patches/osu/0033-original-song-buffering.patch) Add an independent song buffering option for gameplay on PipeWire.
- [0034](patches/osu/0034-editor-selection-outlines.patch) Draw yellow outlines for the entire osu! editor selection, including sliders and spinners outside the current time window.
- [0035](patches/osu/0035-full-strength-editor-selection.patch) Keep original yellow outline strength on dense maps and draw slider tail markers throughout the selection.
- [0036](patches/osu/0036-default-hitsound-delay.patch) Default hitsound delay to 24 ms and keep existing saved values, including 0 ms.

## Licence and trademark

The patches in this repository are licensed under the MIT licence ([LICENSE](LICENSE)).

Prebuilt releases are distributed for non-commercial use only and include code and resources from upstream projects (full licence texts and copyright notices in [THIRD_PARTY_LICENSES.txt](THIRD_PARTY_LICENSES.txt)):

- [`ppy/osu`](https://github.com/ppy/osu) under the MIT licence (Copyright ppy Pty Ltd)
- [`ppy/osu-framework`](https://github.com/ppy/osu-framework) under the MIT licence (Copyright ppy Pty Ltd)
- [`ppy/osu-resources`](https://github.com/ppy/osu-resources) under [CC-BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/) (Copyright ppy Pty Ltd), with commercial Torus and Venera fonts and osu! logo textures stripped from the packaged assembly
- Bundled fonts (Inter, Noto, Outfit, Plus Jakarta Sans, and Orbitron) under [SIL OFL 1.1](https://scripts.sil.org/OFL)
- [BASS](https://www.un4seen.com/bass.html) (`bass`, `bass_fx`, `bassmix`, `basswasapi`) by Un4seen Developments Ltd. under its non-commercial freeware licence
- [FFmpeg](https://ffmpeg.org/) (`avcodec-58`, `avformat-58`, `avutil-56`, `swscale-5`, built via [`ppy/osu-framework-ffmpeg`](https://github.com/ppy/osu-framework-ffmpeg)) and [vkd3d](https://gitlab.winehq.org/wine/vkd3d) (macOS) under LGPL 2.1+
- [`libsdl-org/SDL`](https://github.com/libsdl-org/SDL) and [`libsdl-org/SDL_shadercross`](https://github.com/libsdl-org/SDL_shadercross) under the zlib licence, with [`KhronosGroup/SPIRV-Cross`](https://github.com/KhronosGroup/SPIRV-Cross) (Apache 2.0 / MIT) and [`microsoft/DirectXShaderCompiler`](https://github.com/microsoft/DirectXShaderCompiler) (University of Illinois / NCSA Open Source License) on Windows and macOS
- [`google/shaderc`](https://github.com/google/shaderc) under the Apache License 2.0 (bundled via `Silk.NET.Shaderc.Native`)
- [`KhronosGroup/MoltenVK`](https://github.com/KhronosGroup/MoltenVK) under the Apache License 2.0 on macOS (bundled via `Ryujinx.MoltenVK`)

"osu!" and "ppy" are trademarks of ppy Pty Ltd and are not covered by the MIT licence.

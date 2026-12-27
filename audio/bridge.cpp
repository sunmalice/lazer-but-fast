// MIT. Linux backend for the subset of ppy.ManagedBass interop used by this client.
// The managed declarations are a compatibility boundary. No native BASS code is used.
#include "mixer.hpp"
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <cstdlib>

using namespace audio;
#define API extern "C" __attribute__((visibility("default")))
namespace {
std::atomic<int> current{-1};
int nextId = 1;
thread_local int error = 0;
SDL_AudioStream *stream = nullptr;
std::jthread silent;
std::once_flag init;
std::mutex devices;
std::set<std::string> names;
std::atomic<double> extraLatency{0};
std::atomic<uint64_t> outputFrames{0}, failedWrites{0}, outputGeneration{0};

// Count accepted frames, not requested device periods. The SDL callback size
// can change. Observe this only from diagnostics and never steer gameplay with it.
struct OutputWindow {
    uint64_t generation = 0, frames = 0;
    double time = 0, elapsedMs = 0, submittedMs = 0;
    void observe(uint64_t deviceGeneration, uint64_t total, double t) {
        if (generation == deviceGeneration && time > 0 && t >= time && total >= frames) {
            elapsedMs = (t - time) * 1000;
            submittedMs = (total - frames) * 1000. / hz;
        } else {
            elapsedMs = submittedMs = 0;
        }
        generation = deviceGeneration;
        time = t;
        frames = total;
    }
};
OutputWindow outputWindow;
int pipewirePeriodFrames = 0;

void setMusicPeriod(int frames) {
    std::lock_guard lock(gate);
    pipewirePeriodFrames = frames;
    for (auto &[id, v] : voices)
        if (v.referenceMs > 0) v.setMusicBuffer(v.referenceMs, frames);
}

void initialise() {
    std::call_once(init, [] {
        av_log_set_level(AV_LOG_ERROR);
        SDL_InitSubSystem(SDL_INIT_AUDIO);
        const char *driver = SDL_GetCurrentAudioDriver();
        // A 32-frame period caused missed callbacks and slowed real gameplay on
        // PipeWire under load. Keep the explicit SDL environment override.
        SDL_SetHintWithPriority(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES,
                                driver && std::string_view(driver) == "pipewire" ? "64" : "128", SDL_HINT_DEFAULT);
        if (auto *s = std::getenv("OSU_SDL_AUDIO_EXTRA_MS")) {
            double ms = std::strtod(s, nullptr);
            if (std::isfinite(ms)) extraLatency = std::clamp(ms, 0., 100.) / 1000;
        }
    });
}
struct DeviceInfo { const char *name, *driver; int flags; };
struct ChannelInfo { int rate, channels, flags, type, bits, plugin, sample; const char *filename; };

SDL_AudioDeviceID device(int index, DeviceInfo *result = nullptr) {
    if (index < 0) return 0;
    initialise();
    std::lock_guard lock(devices);
    SDL_AudioDeviceID id = SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK;
    const char *name = index ? "Default" : "No sound";
    if (index >= 2) {
        int count = 0;
        auto list = SDL_GetAudioPlaybackDevices(&count);
        id = list && index - 2 < count ? list[index - 2] : 0;
        SDL_free(list);
        if (!id || !(name = SDL_GetAudioDeviceName(id))) return 0;
    }
    const char *driver = SDL_GetCurrentAudioDriver();
    if (result) *result = {names.emplace(name).first->c_str(), driver ? driver : "none",
                           1 | (index == 1 ? 2 : 0) | (index == current ? 4 : 0)};
    return id;
}

void SDLCALL fill(void *, SDL_AudioStream *s, int additional, int) {
    if (additional <= 0) return;
    double begin = now();
    // Queued bytes are in the input format (48 kHz float stereo). SDL has already
    // consumed the previous block, so also account for the hardware output period.
    constexpr int stride = sizeof(float) * 2;
    double delay = period + std::max(0, SDL_GetAudioStreamQueued(s)) / double(stride * hz) + extraLatency;
    latency = delay;
    int total = (additional + stride - 1) / stride;
    float data[4096 * 2];
    for (int i = 0; i < total; i += 4096) {
        int count = std::min(total - i, 4096);
        mix(data, count, begin + delay + i / double(hz));
        if (!SDL_PutAudioStreamData(s, data, count * stride)) {
            failedWrites.fetch_add(1, std::memory_order_relaxed);
            break;
        }
        outputFrames.fetch_add(count, std::memory_order_relaxed);
    }
    cpu = cpu * .95f + float((now() - begin) * hz / total * 5);
    ++callbacks;
}

void closeOutput() {
    if (stream) SDL_DestroyAudioStream(stream);
    stream = nullptr;
    if (silent.joinable()) { silent.request_stop(); silent.join(); }
    current = -1;
}

Voice *voice(int id) {
    auto i = voices.find(id);
    return i == voices.end() ? nullptr : &i->second;
}
void detach(int id, Voice &v) {
    if (auto i = buses.find(v.mixer); i != buses.end()) std::erase(i->second.members, id);
    v.mixer = 0;
}
int addVoice(std::shared_ptr<Clip> clip, bool sample, int flags) {
    auto &v = voices[nextId];
    v.clip = std::move(clip);
    v.flags = flags;
    v.bytes = (flags & 256) ? 4 : 2;
    v.sample = sample;
    return nextId++;
}
int decode(Input input, bool sample, int flags) {
    error = 0;
    try {
        auto clip = sample ? pcmSample(input) : nullptr;
        // Waveform readers request float data and must have random access immediately.
        if (!clip) clip = Decoder().decode(input, !sample && !(flags & 256));
        if (!clip) { error = 41; return 0; }
        std::lock_guard lock(gate);
        if (!sample) return addVoice(std::move(clip), false, flags);
        samples[nextId] = std::move(clip);
        return nextId++;
    } catch (...) { error = 1; return 0; }
}
}

API const char *LazerAudioReport() {
    static thread_local char report[512];
    const char *driver = SDL_GetCurrentAudioDriver();
    double position = 0, rate = 0;
    int tracks = 0, musicFrames = 0;
    double elapsedMs = 0, submittedMs = 0;
    {
        std::lock_guard lock(gate);
        double t = now();
        if (current > 0) {
            outputWindow.observe(outputGeneration.load(), outputFrames.load(std::memory_order_relaxed), t);
            elapsedMs = outputWindow.elapsedMs;
            submittedMs = outputWindow.submittedMs;
        }
        for (auto &[id, bus] : buses) for (int key : bus.members) {
            const auto &v = voices.at(key);
            if (v.sample || !v.active()) continue;
            if (v.music) musicFrames = std::max(musicFrames, v.music->frames);
            if (++tracks == 1) {
                position = v.audible(t) * 1000 / v.clip->rate;
                rate = v.freq * v.tempo * (v.reverse ? -1 : 1);
            }
        }
    }
    snprintf(report, sizeof(report), "SDL3/FFmpeg %s driver=%s device=%d rate=%d period_ms=%.3f estimated_output_ms=%.3f extra_ms=%.3f "
             "callbacks=%llu samples=%llu spaced=%llu tracks=%d song_ms=%.3f speed=%.3f mix_cpu_pct=%.2f "
             "window_ms=%.3f submitted_ms=%.3f shortfall_ms=%.3f failed_writes=%llu song_queue_frames=%d",
             av_version_info(), driver ? driver : "none", int(current), hz, period * 1000, latency * 1000, extraLatency * 1000,
             (unsigned long long)callbacks, (unsigned long long)hits, (unsigned long long)spaced, tracks, position, rate, double(cpu),
             elapsedMs, submittedMs, elapsedMs - submittedMs, (unsigned long long)failedWrites, musicFrames);
    return report;
}
API int BASS_ErrorGetCode() { return error; }
API float BASS_GetCPU() { return cpu; }
API int BASS_GetDevice() { return current; }
API int BASS_GetDeviceInfo(int i, DeviceInfo *result) { return device(i, result) != 0; }
API int BASS_SetDevice(int i) { return i == current; }
API int BASS_GetConfig(int key) { return key == 42; } // Device names are UTF-8.
API int BASS_SetConfig(int, int) { return 1; } // Legacy test harness sets its polling period.
API int BASS_Init(int i, int, int, void *, void *) {
    error = 0;
    if (i < 0) i = 1;
    auto id = device(i);
    if (!id) { error = 23; return 0; }
    closeOutput();
    ++outputGeneration;
    if (i == 0) {
        period = latency = 0.;
        setMusicPeriod(0);
        silent = std::jthread([](std::stop_token stop) {
            auto next = std::chrono::steady_clock::now();
            while (!stop.stop_requested()) {
                float data[192];
                mix(data, 96, now());
                next += std::chrono::milliseconds(2);
                std::this_thread::sleep_until(next);
            }
        });
    } else {
        SDL_AudioSpec format{SDL_AUDIO_F32, 2, hz};
        stream = SDL_OpenAudioDeviceStream(id, &format, fill, nullptr);
        if (!stream) { error = 3; return 0; }
        int frames = 0;
        SDL_AudioSpec actual{};
        period = SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(stream), &actual, &frames) && actual.freq > 0
            ? frames / double(actual.freq) : 128. / hz;
        const char *driver = SDL_GetCurrentAudioDriver();
        setMusicPeriod(driver && std::string_view(driver) == "pipewire" && frames > 0 && actual.freq > 0
            ? int(std::lround(period * hz)) : 0);
        latency = period + extraLatency;
        if (!SDL_ResumeAudioStreamDevice(stream)) { closeOutput(); error = 3; return 0; }
    }
    current = i;
    return 1;
}
API int BASS_Free() { closeOutput(); return 1; }
API int BASS_StreamCreateFileUser(int, int flags, File *file, void *user) {
    if (!file || !file->read || !file->length) return 0;
    Input input{nullptr, std::max<int64_t>(0, file->length(user)), 0, file, user};
    return decode(input, false, flags);
}
API int BASS_SampleLoad(int mem, const uint8_t *data, int64_t offset, int length, int, int) {
    if (current < 0) { error = 8; return 0; }
    if (!mem || !data || offset || length < 1) return 0;
    return decode({data, length}, true, 0);
}
API int BASS_SampleGetChannel(int id, int) {
    std::lock_guard lock(gate);
    auto i = samples.find(id);
    return i == samples.end() ? 0 : addVoice(i->second, true, 0);
}
API int BASS_SampleFree(int id) {
    std::lock_guard lock(gate);
    return samples.erase(id);
}
API int BASS_StreamFree(int id) {
    std::unique_lock lock(gate);
    if (auto *v = voice(id)) {
        detach(id, *v);
        auto node = voices.extract(id);
        lock.unlock(); // PCM and time stretcher destruction can take longer than a mix block.
        auto &removed = node.mapped();
        if (removed.onFree) removed.onFree(removed.syncId, id, 0, removed.user);
        return 1;
    }
    auto bus = buses.find(id);
    if (bus == buses.end()) return 0;
    for (int key : bus->second.members) voices.at(key).mixer = 0;
    buses.erase(bus);
    return 1;
}
API int BASS_ChannelGetInfo(int id, ChannelInfo *info) {
    std::lock_guard lock(gate);
    auto *v = voice(id);
    if (!v || !info) return 0;
    *info = {v->clip->rate, v->clip->channels, v->flags, v->clip->type, v->bytes * 8, 0, 0, nullptr};
    return 1;
}
API int64_t BASS_ChannelGetLength(int id, int) {
    std::lock_guard lock(gate);
    if (auto *v = voice(id)) return v->clip->frames() * v->stride();
    if (auto s = samples.find(id); s != samples.end()) return int64_t(s->second->pcm.size()) * 2;
    return -1;
}
API double BASS_ChannelBytes2Seconds(int id, int64_t bytes) {
    std::lock_guard lock(gate);
    if (auto *v = voice(id)) return double(bytes) / (v->stride() * v->clip->rate);
    if (auto s = samples.find(id); s != samples.end()) return double(bytes) / (2 * s->second->channels * s->second->rate);
    return -1;
}
API int64_t BASS_ChannelSeconds2Bytes(int id, double time) {
    std::lock_guard lock(gate);
    if (auto *v = voice(id); v && std::isfinite(time))
        return std::llround(std::clamp(time * v->clip->rate, 0., double(v->clip->frames()))) * v->stride();
    return -1;
}
API int BASS_ChannelGetAttribute(int id, int attr, float *value) {
    std::lock_guard lock(gate);
    auto *v = voice(id);
    if (!v || !value) return 0;
    switch (attr) {
        case 1: *value = v->clip->rate * v->freq; break;
        case 2: *value = v->volume; break;
        case 3: *value = v->pan; break;
        case 12: *value = v->clip->bitrate; break;
        default: return 0;
    }
    return 1;
}
API int BASS_ChannelSetAttribute(int id, int attr, float value) {
    if (!std::isfinite(value)) return 0;
    std::lock_guard lock(gate);
    auto *v = voice(id);
    if (!v) return attr == 13 && buses.contains(id);
    switch (attr) {
        case 1: {
            double freq = std::clamp(double(value) / v->clip->rate, .0001, 100.);
            if (freq != v->freq) { v->freq = freq; v->resetStretch(); }
            break;
        }
        case 2: v->volume = value; break;
        case 3: v->pan = std::clamp(value, -1.f, 1.f); break;
        case 65536: v->setTempo(std::clamp(1. + value / 100., .05, 10.)); break;
        case 69632:
            if (v->reverse != (value < 0)) { v->reverse = value < 0; v->resetStretch(); }
            break;
        default: return 0;
    }
    return 1;
}
API int BASS_ChannelFlags(int id, int flags, int mask) {
    std::lock_guard lock(gate);
    if (auto *v = voice(id)) return v->flags = (v->flags & ~mask) | (flags & mask);
    return -1;
}
API int BASS_ChannelPlay(int id, int) {
    std::lock_guard lock(gate);
    return buses.contains(id);
}
API int BASS_ChannelIsActive(int id) {
    std::lock_guard lock(gate);
    auto *v = voice(id);
    if (!v) return buses.contains(id);
    return !v->completed(now());
}
API int BASS_ChannelSetPosition(int id, int64_t bytes, int) {
    std::lock_guard lock(gate);
    if (auto *v = voice(id)) {
        if (bytes < 0 || bytes >= v->clip->frames() * v->stride()) return 0;
        v->seek(bytes / v->stride());
        return 1;
    }
    return buses.contains(id);
}
API int BASS_Mixer_ChannelSetPosition(int id, int64_t bytes, int mode) {
    return BASS_ChannelSetPosition(id, bytes, mode);
}
API int64_t BASS_Mixer_ChannelGetPosition(int id, int) {
    std::lock_guard lock(gate);
    if (auto *v = voice(id)) return std::llround(v->audible(now())) * v->stride();
    return -1;
}
API int BASS_Mixer_StreamCreate(int, int, int) {
    std::lock_guard lock(gate);
    buses.try_emplace(nextId);
    return nextId++;
}
API int BASS_Mixer_StreamAddChannel(int bus, int id, int flags) {
    std::lock_guard lock(gate);
    auto *v = voice(id);
    if (!v || !buses.contains(bus) || v->mixer == bus) return 0;
    detach(id, *v);
    buses.at(bus).members.push_back(id);
    v->mixer = bus;
    v->mixFlags = flags;
    return 1;
}
API int BASS_Mixer_ChannelRemove(int id) {
    std::lock_guard lock(gate);
    if (auto *v = voice(id)) { detach(id, *v); return 1; }
    return 0;
}
API int BASS_Mixer_ChannelFlags(int id, int flags, int mask) {
    std::lock_guard lock(gate);
    auto *v = voice(id);
    if (!v) return -1;
    if ((mask & flags & pause_bit) && v->active()) {
        // Preserve the music queue across a pause. A real seek clears it.
        if (v->music) v->used = 0;
        else v->seek(v->audible(now()));
    }
    return v->mixFlags = (v->mixFlags & ~mask) | (flags & mask);
}
API int BASS_Mixer_StreamGetChannels(int id, int *out, int count) {
    std::lock_guard lock(gate);
    if (!buses.contains(id)) return 0;
    auto &list = buses.at(id).members;
    if (out && count > 0) std::copy_n(list.begin(), std::min<int>(count, list.size()), out);
    return list.size();
}
API void LazerScheduleDelayed(int id, double age, int delayMs) {
    double request = now() - (std::isfinite(age) ? std::clamp(age, 0., .05) : 0.);
    std::lock_guard lock(gate);
    if (auto *v = voice(id); v && v->sample) {
        v->requested = request;
        v->delayFrames = std::clamp(delayMs, 0, 40) * (hz / 1000);
        v->pending = true;
    }
}
API void LazerSchedule(int id, double age) {
    LazerScheduleDelayed(id, age, 0);
}
API void LazerGameplayMusicBuffer(int id, int referenceMs) {
    std::lock_guard lock(gate);
    if (auto *v = voice(id)) v->setMusicBuffer(referenceMs, pipewirePeriodFrames);
}
API int LazerTrackState(int id, double restart) {
    std::lock_guard lock(gate);
    if (auto *v = voice(id)) {
        v->restart = std::isfinite(restart) ? restart * v->clip->rate / 1000 : 0;
        return v->completed(now());
    }
    return 0;
}

namespace {
// Windowed radix-2 FFT for gameplay spectrum displays and waveform generation.
// The shared clip keeps FFT work off the mixer's critical section.
int dataFor(int id, float *out, int length, bool live) {
    std::shared_ptr<Clip> clip;
    int64_t cursor;
    int count, stride, n = 0;
    error = 0;
    if (!out) return -1;
    if (length < 0) {
        if (length != int(0x80000001u) && length != int(0x80000002u)) return -1;
        n = length == int(0x80000001u) ? 512 : 1024;
    }
    {
        std::lock_guard lock(gate);
        auto *v = voice(id);
        if (!v || (!n && v->bytes != 4)) return -1;
        clip = v->clip;
        cursor = int64_t(live ? v->audible(now()) : v->pos);
        stride = v->stride();
        count = int(std::min<int64_t>(n ? n : length / stride, clip->frames() - cursor));
        if (count <= 0) { error = 45; return -1; }
        if (!live) v->pos += count;
    }
    if (!n) std::memcpy(out, clip->pcm.data() + cursor * clip->channels, count * stride);
    else {
        std::complex<float> x[1024]{};
        for (int i = 0; i < count; ++i) {
            float mono = (clip->at(cursor + i, 0) + clip->at(cursor + i, 1)) * .5f;
            x[i] = mono * float(.5 - .5 * std::cos(2 * pi * i / n));
        }
        for (int i = 1, j = 0; i < n; ++i) {
            int bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) std::swap(x[i], x[j]);
        }
        for (int len = 2; len <= n; len *= 2) {
            auto step = std::polar(1.f, float(-2 * pi / len));
            for (int i = 0; i < n; i += len) {
                std::complex<float> w(1, 0);
                for (int k = 0; k < len / 2; ++k, w *= step) {
                    auto a = x[i+k], b = x[i+k+len/2] * w;
                    x[i+k] = a+b;
                    x[i+k+len/2] = a-b;
                }
            }
        }
        for (int i = 0; i < n / 2; ++i) out[i] = std::abs(x[i]) * (4.f / n);
    }
    return count * stride;
}
}
API int BASS_ChannelGetData(int id, float *out, int length) { return dataFor(id, out, length, false); }
API int BASS_Mixer_ChannelGetData(int id, float *out, int length) { return dataFor(id, out, length, true); }
API int BASS_Mixer_ChannelGetLevelEx(int id, float *out, float seconds, int) {
    if (!out) return -1;
    out[0] = out[1] = 0;
    std::lock_guard lock(gate);
    auto *v = voice(id);
    if (!v) return -1;
    int64_t pos = int64_t(v->audible(now()));
    int64_t end = std::min(v->clip->frames(), pos + int64_t(v->clip->rate * seconds));
    for (; pos < end; ++pos)
        for (int ch = 0; ch < 2; ++ch) out[ch] = std::max(out[ch], std::abs(v->clip->at(pos, ch)));
    return 1;
}
API int BASS_ChannelGetLevelEx(int id, float *out, float seconds, int flags) {
    return BASS_Mixer_ChannelGetLevelEx(id, out, seconds, flags) >= 0;
}
API int BASS_ChannelSetFX(int bus, int type, int priority) {
    std::lock_guard lock(gate);
    if (!buses.contains(bus) || (type != 65555 && type != 65545 && type != 65547 && type != 65549)) return 0;
    auto &effects = buses.at(bus).effects;
    auto where = std::find_if(effects.begin(), effects.end(), [=](auto &e) { return e.priority < priority; });
    effects.insert(where, Effect{nextId, type, priority});
    return nextId++;
}
API int BASS_FXSetParameters(int id, const void *params) {
    if (!params) return 0;
    std::lock_guard lock(gate);
    for (auto &[key,bus] : buses) for (auto &e : bus.effects) if (e.id == id) {
        if (e.type == 65555) {
            struct Filter { int mode; float centre, gain, bandwidth, q; } f;
            std::memcpy(&f, params, sizeof f);
            e.filter(f.mode == 1, f.centre, f.q);
        } else {
            float levels[2];
            std::memcpy(levels, params, sizeof levels);
            e.dry = levels[0];
            e.wet = levels[1];
        }
        return 1;
    }
    return 0;
}
API int BASS_ChannelRemoveFX(int bus, int id) {
    std::lock_guard lock(gate);
    if (!buses.contains(bus)) return 0;
    return std::erase_if(buses.at(bus).effects, [=](auto &e) { return e.id == id; }) > 0;
}

// ppy.ManagedBass holds the FileProcedures delegates until its stream-free hook runs.
API int BASS_ChannelSetSync(int id, int type, int64_t, void (*callback)(int,int,int,void *), void *user) {
    std::lock_guard lock(gate);
    auto *v = voice(id);
    if (!v || (type & 0xffff) != 8) return 0;
    v->onFree = callback;
    v->user = user;
    return v->syncId = nextId++;
}
API int BASS_Mixer_ChannelGetMixer(int id) {
    std::lock_guard lock(gate);
    auto *v = voice(id);
    return v ? v->mixer : 0;
}

// MIT. Stereo float mixer. Positions and rates are in source frames.
#pragma once
#include "decoder.hpp"
#include <SDL3/SDL.h>
#include <SoundTouch.h>
#include <bit>
#include <map>
#include <numbers>
#include <mutex>
#include <atomic>
#include <chrono>
#include <complex>

namespace audio {
constexpr int hz = 48000, block = 512, pause_bit = 0x20000, loop_bit = 4;
constexpr double pi = std::numbers::pi;
inline double now() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// A playout anchor describes one span of the queued audio, including its speed at mix time.
// This keeps a seek, rate change or callback boundary from moving the reported clock early.
struct Anchor {
    double start = 0, pos = 0, step = 0;
    int count = 0;
    double position(double t) const {
        return pos + step * std::clamp((t - start) * hz, 0., double(count));
    }
};

// Keep the low-latency device period for live samples. For gameplay music,
// reproduce the power-of-two graph quantum observed with the original device
// request. The device itself already supplies one period of that queue.
struct MusicQueue {
    std::array<float, block * 2> pcm{};
    int frames = 0, cursor = 0, tail = 0;

    static int capacity(int referenceMs, int periodFrames) {
        if (referenceMs <= 0 || periodFrames <= 0) return 0;
        unsigned request = unsigned(std::min<int64_t>(block, int64_t(referenceMs) * hz / 1000));
        return std::max(0, int(std::bit_floor(request)) - periodFrames);
    }
    void reset() {
        cursor = tail = 0;
        std::fill_n(pcm.data(), frames * 2, 0.f);
    }
    void push(float *dst, float left, float right) {
        dst[0] += std::exchange(pcm[2 * cursor], left);
        dst[1] += std::exchange(pcm[2 * cursor + 1], right);
        if (++cursor == frames) cursor = 0;
    }
};

struct Voice {
    std::shared_ptr<Clip> clip;
    void (*onFree)(int, int, int, void *) = nullptr;
    void *user = nullptr;
    int syncId = 0;
    int mixer = 0, flags = 0, mixFlags = pause_bit, bytes = 2;
    bool sample = false, ended = false, reverse = false, pending = false;
    double pos = 0, restart = 0, freq = 1, tempo = 1, requested = 0, endTime = 0;
    int delayFrames = 0;
    float volume = 1, pan = 0;
    // Retain over 100 ms of history even with 32-frame PipeWire callbacks.
    std::array<Anchor, 192> history{};
    unsigned head = 0, used = 0;
    std::unique_ptr<soundtouch::SoundTouch> stretch;
    double feed = 0;
    bool drained = false;
    int stride() const { return bytes * clip->channels; }
    int referenceMs = 0;
    std::unique_ptr<MusicQueue> music;

    // Called on the control thread, never allocate or resize inside render().
    void setMusicBuffer(int ms, int periodFrames) {
        if (sample) return;
        referenceMs = ms;
        int frames = MusicQueue::capacity(ms, periodFrames);
        if (frames == 0) {
            music.reset();
            return;
        }
        if (music && music->frames == frames) return;
        music = std::make_unique<MusicQueue>();
        music->frames = frames;
    }

    bool hasTail() const { return music && music->tail > 0; }
    bool active() const { return mixer && !(mixFlags & pause_bit) && (!ended || hasTail()); }
    bool completed(double t) const { return ended && !hasTail() && t >= endTime; }

    double audible(double t) const {
        if (!used || sample) return pos;
        for (unsigned n = 1; n <= used; ++n) {
            const auto &a = history[(head - n) % history.size()];
            if (t >= a.start || n == used)
                return std::clamp(a.position(t), 0., double(clip->frames()));
        }
        return pos;
    }
    void resetStretch() {
        if (stretch) stretch->clear();
        feed = pos;
        drained = false;
    }
    void seek(double value) {
        pos = std::clamp(value, 0., double(clip->frames()));
        clip->request(int64_t(pos));
        ended = false;
        used = 0;
        if (music) music->reset();
        resetStretch();
    }
    void setTempo(double value) {
        if (value == tempo) return;
        tempo = value;
        if (tempo != 1 && !stretch) {
            stretch = std::make_unique<soundtouch::SoundTouch>();
            stretch->setSampleRate(hz);
            stretch->setChannels(2);
            stretch->setSetting(SETTING_USE_QUICKSEEK, 1);
            stretch->setSetting(SETTING_SEQUENCE_MS, 30);
            stretch->setSetting(SETTING_OVERLAP_MS, 4);
        }
        resetStretch();
        if (stretch) stretch->setTempo(tempo);
    }

    void read(float *dst, int n, double &cursor, double step) const {
        for (int i = 0; i < n; ++i, cursor += step) {
            double at = std::clamp(cursor, 0., double(clip->frames() - 1));
            int64_t index = int64_t(at), next = std::min(index + 1, clip->frames() - 1);
            for (int ch = 0; ch < 2; ++ch) {
                float a = clip->at(index, ch), b = clip->at(next, ch);
                *dst++ = a + (b - a) * float(at - index);
            }
        }
    }

    void render(float *bus, int n, double start) {
        float left = volume * (1 - std::max(0.f, pan)), right = volume * (1 + std::min(0.f, pan));
        double step = (reverse ? -1 : 1) * freq * clip->rate / hz;
        float pcm[block * 2];
        while (n > 0 && !ended) {
            double remain = reverse ? pos : clip->frames() - pos;
            int count = int(std::min(double(n), std::ceil(std::max(0., remain) / (std::abs(step) * tempo))));
            if (count > 0) {
                if (clip->pages) {
                    int64_t first = std::clamp<int64_t>(int64_t(pos), 0, clip->frames() - 1);
                    int64_t last = std::clamp<int64_t>(int64_t(pos + step * tempo * count) + 1, 0, clip->frames() - 1);
                    if (!clip->available(first)) { clip->request(first); return; }
                    if (!clip->available(last)) { clip->request(last); return; }
                }
                if (!sample) {
                    history[head++ % history.size()] = {start, pos, step * tempo, count};
                    used = std::min<unsigned>(used + 1, history.size());
                }
                if (tempo == 1) read(pcm, count, pos, step);
                else {
                    float input[block * 2];
                    while (stretch->numSamples() < unsigned(count) && !drained) {
                        double available = reverse ? feed : clip->frames() - feed;
                        int take = int(std::min(double(block), std::ceil(std::max(0., available) / std::abs(step))));
                        if (!take) {
                            stretch->flush();
                            drained = true;
                        } else {
                            // The time stretcher can read ahead of the song cursor.
                            // Keep its input intact until both ends of this block exist.
                            if (clip->pages) {
                                auto a = std::clamp<int64_t>(int64_t(feed), 0, clip->frames() - 1);
                                auto b = std::clamp<int64_t>(int64_t(feed + step * take), 0, clip->frames() - 1);
                                auto lo = std::min(a, b), hi = std::min(clip->frames() - 1, std::max(a, b) + 1);
                                for (int64_t i = lo / Clip::page_size; i <= hi / Clip::page_size; ++i) {
                                    if (!clip->available(i * Clip::page_size)) {
                                        clip->request(i * Clip::page_size);
                                        return;
                                    }
                                }
                            }
                            read(input, take, feed, step);
                            stretch->putSamples(input, take);
                        }
                    }
                    int produced = stretch->receiveSamples(pcm, count);
                    std::fill(pcm + 2 * produced, pcm + 2 * count, 0.f);
                    pos += count * step * tempo;
                }
                if (music) {
                    for (int i = 0; i < count; ++i, bus += 2)
                        music->push(bus, pcm[2 * i] * left, pcm[2 * i + 1] * right);
                } else {
                    for (int i = 0; i < count; ++i) {
                        *bus++ += pcm[2 * i] * left;
                        *bus++ += pcm[2 * i + 1] * right;
                    }
                }
                start += count / double(hz);
                n -= count;
            }
            if (reverse ? pos <= 0 : pos >= clip->frames()) {
                if (flags & loop_bit) {
                    pos = reverse ? double(clip->frames()) : std::clamp(restart, 0., double(clip->frames() - 1));
                    resetStretch();
                } else {
                    pos = reverse ? 0 : clip->frames();
                    ended = true;
                    endTime = start;
                    if (music) music->tail = music->frames;
                    break;
                }
            }
        }
        // Render the last queued frames before notifying the gameplay clock.
        if (hasTail()) {
            int take = std::min(n, music->tail);
            for (int i = 0; i < take; ++i, bus += 2) music->push(bus, 0, 0);
            music->tail -= take;
            endTime = start + take / double(hz);
        }
    }
};

// Low/high-pass biquads for gameplay transitions and modulated menu effects.
struct Effect {
    int id, type, priority;
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, phase = 0;
    double z1[2]{}, z2[2]{};
    float dry = 0.5f, wet = 0.5f;
    std::array<float, 4096> delay{};
    unsigned cursor = 0;
    void filter(bool high, double cutoff, double q) {
        double omega = 2 * pi * std::clamp(cutoff, 1., hz * .49) / hz;
        double c = std::cos(omega), alpha = std::sin(omega) / (2 * std::max(q, .01));
        b0 = b2 = (1 + (high ? c : -c)) / (2 * (1 + alpha));
        b1 = (high ? -2 : 2) * b0;
        a1 = -2 * c / (1 + alpha);
        a2 = (1 - alpha) / (1 + alpha);
    }
    void process(float *data, int n) {
        for (int i = 0; i < n; ++i) {
            double lfo = 0;
            if (type != 65555) {
                phase += 2 * pi * (type == 65545 ? 2 : 0.8) / hz;
                lfo = .5 + .5 * std::sin(phase);
                if (type == 65545 && i % 16 == 0) filter(false, 350 + 2200 * lfo, 3);
            }
            for (int ch = 0; ch < 2; ++ch) {
                double x = *data, y;
                if (type == 65549) {
                    y = delay[(cursor - 2 * unsigned(670 + lfo * 240)) % delay.size()];
                    delay[cursor++ % delay.size()] = float(x);
                } else if (type == 65547) {
                    double k = .1 + .85 * lfo;
                    y = z1[ch] - k * x;
                    z1[ch] = x + k * y;
                } else {
                    y = b0 * x + z1[ch];
                    z1[ch] = b1 * x - a1 * y + z2[ch];
                    z2[ch] = b2 * x - a2 * y;
                }
                *data++ = float(type == 65555 ? y : dry * x + wet * y);
            }
        }
    }
};

struct Bus {
    std::vector<int> members;
    std::vector<Effect> effects;
};

inline std::mutex gate;
inline std::map<int, Voice> voices;
inline std::map<int, Bus> buses;
inline std::map<int, std::shared_ptr<Clip>> samples;
inline std::atomic<double> period{0}, latency{0};
inline std::atomic<float> cpu{0};
inline std::atomic<uint64_t> callbacks{0}, hits{0}, spaced{0};

// Map the input timestamp into the same clock as the song. If the matching sample
// has already been submitted, start at frame zero and preserve relative spacing.
inline void mix(float *out, int frames, double start) {
    std::lock_guard lock(gate);
    double first = start;
    for (auto &[id, bus] : buses)
        for (int key : bus.members) {
            auto &v = voices.at(key);
            if (v.pending && !v.delayFrames && v.active()) first = std::min(first, v.requested);
        }
    float temp[2 * block];
    for (int offset = 0; offset < frames; offset += block) {
        int n = std::min(block, frames - offset);
        std::fill_n(out, n * 2, 0.f);
        for (auto &[id, bus] : buses) {
            if (bus.members.empty()) continue;
            std::fill_n(temp, n * 2, 0.f);
            for (int key : bus.members) {
                auto &v = voices.at(key);
                if (!v.active()) continue;
                int skip = 0;
                if (v.pending) {
                    if (v.delayFrames) {
                        // Resolve the target against the song timeline once, including time
                        // already spent dispatching the input and queueing the audio buffer.
                        // Then count actual output frames across callbacks, even if they jitter.
                        double elapsed = (start - v.requested) * hz;
                        v.delayFrames -= int(std::round(std::clamp(elapsed, 0., double(v.delayFrames))));
                    } else {
                        // Preserve the relative spacing of simultaneous immediate requests.
                        v.delayFrames = int(std::round(std::clamp((v.requested - first) * hz, 0., double(frames - 1))));
                    }
                    v.pending = false;
                    ++hits;
                    if (v.delayFrames) ++spaced;
                }
                if (v.delayFrames) {
                    skip = std::min(n, v.delayFrames);
                    v.delayFrames -= skip;
                    if (skip == n) continue;
                }
                v.render(temp + 2 * skip, n - skip, start + (offset + skip) / double(hz));
            }
            for (auto &effect : bus.effects) effect.process(temp, n);
            for (int i = 0; i < n * 2; ++i) out[i] += temp[i];
        }
        for (int i = 0; i < n * 2; ++i)
            out[i] = std::isfinite(out[i]) ? std::clamp(out[i], -1.f, 1.f) : 0.f;
        out += 2 * n;
    }
}
}

// MIT. Audio decoding is independent of the client's bundled FFmpeg video libraries.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <thread>
#include <utility>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/vorbis_parser.h>
#include <libavformat/avformat.h>
#include <libavutil/intreadwrite.h>
#include <libswresample/swresample.h>
}

namespace audio {
struct File {
    void (*close)(void *);
    int64_t (*length)(void *);
    int (*read)(void *, int, void *);
    int (*seek)(int64_t, void *);
};

// Only read bytes supplied by the game. No URL protocols, external files or network access.
struct Input {
    const uint8_t *bytes = nullptr;
    int64_t length = 0, pos = 0;
    File *file = nullptr;
    void *user = nullptr;
    static int read(void *ctx, uint8_t *dst, int n) {
        auto &in = *static_cast<Input *>(ctx);
        if (in.file) n = in.file->read(dst, n, in.user);
        else {
            n = int(std::min<int64_t>(n, in.length - in.pos));
            std::memcpy(dst, in.bytes + in.pos, n);
        }
        if (n <= 0) return AVERROR_EOF;
        in.pos += n;
        return n;
    }
    static int64_t seek(void *ctx, int64_t offset, int mode) {
        auto &in = *static_cast<Input *>(ctx);
        mode &= ~AVSEEK_FORCE;
        if (!in.length) return AVERROR(ENOSYS);
        if (mode == AVSEEK_SIZE) return in.length;
        if (mode != SEEK_SET && mode != SEEK_CUR && mode != SEEK_END) return AVERROR(EINVAL);
        auto base = mode == SEEK_SET ? 0 : mode == SEEK_CUR ? in.pos : in.length;
        if (offset < -base || offset > in.length - base) return AVERROR(EINVAL);
        if (in.file && !in.file->seek(base + offset, in.user)) return AVERROR(EIO);
        return in.pos = base + offset;
    }
};

struct Clip {
    int rate = 0, channels = 0, type = 0, bitrate = 0;
    std::vector<float> pcm;
    // Long music tracks publish immutable PCM pages. Only the worker writes them.
    static constexpr int page_size = 16384;
    int64_t length = 0;
    std::unique_ptr<float[]> pages;
    std::unique_ptr<std::atomic<bool>[]> ready;
    std::atomic<int> wanted{0};
    std::jthread worker; // destroyed before page storage

    int64_t frames() const { return pages ? length : int64_t(pcm.size()) / channels; }
    bool available(int64_t index) const {
        return !pages || ready[index / page_size].load(std::memory_order_acquire);
    }
    void request(int64_t index) {
        if (pages && index >= 0 && index < length && !available(index))
            wanted.store(int(index / page_size), std::memory_order_relaxed);
    }
    float at(int64_t index, int ch) const {
        if (!available(index)) return 0;
        return (pages ? pages.get() : pcm.data())[index * channels + (channels == 1 ? 0 : ch)];
    }
};

// Skip container probing on the audio thread for ordinary uncompressed samples.
// Accept only unambiguous RIFF PCM layouts. Delegate all other formats to FFmpeg.
inline std::shared_ptr<Clip> pcmSample(const Input &in) {
    auto *p = in.bytes;
    if (!p || in.length < 44 || in.length > 16 * 1024 * 1024 || std::memcmp(p, "RIFF", 4) ||
        AV_RL32(p + 4) != in.length - 8 || std::memcmp(p + 8, "WAVEfmt ", 8) ||
        AV_RL32(p + 16) != 16 || AV_RL16(p + 20) != 1 || AV_RL16(p + 34) != 16) return {};
    int channels = AV_RL16(p + 22);
    unsigned rate = AV_RL32(p + 24);
    if ((channels != 1 && channels != 2) || rate < 1000 || rate > 384000 ||
        AV_RL16(p + 32) != 2 * channels || AV_RL32(p + 28) != rate * 2 * channels) return {};
    for (int64_t offset = 36; offset <= in.length - 8;) {
        int64_t bytes = AV_RL32(p + offset + 4);
        if (bytes > in.length - offset - 8) return {};
        if (std::memcmp(p + offset, "data", 4) == 0) {
            if (bytes == 0 || bytes % (2 * channels) || offset + 8 + bytes != in.length) return {};
            auto clip = std::make_shared<Clip>();
            clip->channels = channels;
            clip->rate = rate;
            clip->type = 0x50001;
            clip->bitrate = int(rate * channels * 16 / 1000);
            clip->pcm.resize(bytes / 2);
            p += offset + 8;
            for (size_t i = 0; i < clip->pcm.size(); ++i)
                clip->pcm[i] = int16_t(AV_RL16(p + i * 2)) * (1.f / 32768);
            return clip;
        }
        if (std::memcmp(p + offset, "LIST", 4) && std::memcmp(p + offset, "JUNK", 4)) return {};
        offset += 8 + bytes + (bytes & 1);
    }
    return {};
}

struct Decoder {
    AVFormatContext *fmt = nullptr;
    AVIOContext *io = nullptr;
    AVCodecContext *codec = nullptr;
    SwrContext *swr = nullptr;
    AVFrame *frame = nullptr;
    AVPacket *packet = nullptr;
    ~Decoder() {
        av_packet_free(&packet);
        av_frame_free(&frame);
        swr_free(&swr);
        avcodec_free_context(&codec);
        avformat_close_input(&fmt);
        if (io) av_freep(&io->buffer);
        avio_context_free(&io);
    }

    struct PacketFree { void operator()(AVPacket *p) const { av_packet_free(&p); } };
    using Packet = std::unique_ptr<AVPacket, PacketFree>;
    std::vector<Packet> packets;
    std::vector<int64_t> offsets;

    // Retain packet references only, never managed file callbacks. MP3 needs bit
    // reservoir pre-roll and Vorbis needs the preceding transform window.
    bool indexTrack(int idx, Clip &clip) {
        auto *stream = fmt->streams[idx];
        AVRational time = stream->time_base;
        AVRational units{1, clip.rate};
        int64_t start = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
        int64_t end = 0;
        size_t bytes = 0;
        int padding = 0;
        // A Vorbis packet's effective duration depends on both transform windows.
        // Packet timestamps alone can drift around short transients.
        auto freeParser = [](AVVorbisParseContext *p) { av_vorbis_parse_free(&p); };
        std::unique_ptr<AVVorbisParseContext, decltype(freeParser)> vorbis(nullptr, freeParser);
        if (codec->codec_id == AV_CODEC_ID_VORBIS) {
            vorbis.reset(av_vorbis_parse_init(codec->extradata, codec->extradata_size));
            if (!vorbis) return false;
        }
        while (av_read_frame(fmt, packet) >= 0) {
            if (packet->stream_index == idx) {
                if (packet->pts == AV_NOPTS_VALUE || packet->duration <= 0 ||
                    packets.size() >= 100000 || (bytes += packet->size) > 96 * 1024 * 1024) return false;
                int64_t pos = av_rescale_q(packet->pts, time, units);
                int64_t first = av_rescale_q(start, time, units);
                if (pos < -1000000000 || pos > 1000000000 || first < -1000000000 || first > 1000000000) return false;
                pos -= first;
                int64_t span = av_rescale_q(packet->duration, time, units);
                if (vorbis) {
                    span = av_vorbis_parse_frame(vorbis.get(), packet->data, packet->size);
                    pos = packets.empty() ? -span : end;
                }
                if (span <= 0 || span > 16384 || (!offsets.empty() && std::abs(pos - end) > 1)) return false;
                end = pos + span;
                padding = 0;
                size_t size = 0;
                const auto *skip = av_packet_get_side_data(packet, AV_PKT_DATA_SKIP_SAMPLES, &size);
                if (skip && size >= 8)
                    padding = skip[4] + (skip[5] << 8);
                offsets.push_back(pos);
                Packet saved(av_packet_alloc());
                if (!saved) return false;
                av_packet_move_ref(saved.get(), packet);
                packets.push_back(std::move(saved));
            }
            av_packet_unref(packet);
        }
        end -= padding;
        if (end < clip.rate || end * clip.channels > 256ll * 1024 * 1024) return false;
        clip.length = end;
        return true;
    }

    void fillPages(Clip &clip, std::stop_token stop) {
        constexpr int page = Clip::page_size;
        int total = int((clip.length + page - 1) / page);
        int next = 0, firstMissing = 0;
        size_t packetIndex = 0;
        int64_t until = 0;
        std::array<float, 16384 * 2> decoded;
        // A decoded frame can straddle two pages. Retain the excess for the next one.
        int64_t frameStart = 0;
        int samples = 0;
        while (!stop.stop_requested()) {
            while (firstMissing < total && clip.available(int64_t(firstMissing) * page)) ++firstMissing;
            if (firstMissing == total) return;
            int request = clip.wanted.load(std::memory_order_relaxed);
            int target = !clip.available(int64_t(request) * page) ? request : next;
            if (target >= total || clip.available(int64_t(target) * page)) target = firstMissing;
            int64_t begin = int64_t(target) * page, limit = std::min(begin + page, clip.length);
            if (target != next) {
                auto i = std::lower_bound(offsets.begin(), offsets.end(), begin - clip.rate / 4);
                packetIndex = size_t(i - offsets.begin());
                avcodec_flush_buffers(codec);
                samples = 0;
                until = begin;
            }
            float *dest = clip.pages.get() + begin * clip.channels;
            std::fill_n(dest, (limit - begin) * clip.channels, 0.f);
            while (!stop.stop_requested()) {
                if (samples > 0) {
                    int64_t left = std::max(begin, frameStart), right = std::min(limit, frameStart + samples);
                    if (left < right)
                        std::copy_n(decoded.data() + (left - frameStart) * clip.channels, (right - left) * clip.channels,
                                    dest + (left - begin) * clip.channels);
                    until = frameStart + samples;
                    if (until >= limit) break;
                    samples = 0;
                }
                if (packetIndex >= packets.size()) break;
                auto *pkt = packets[packetIndex++].get();
                if (avcodec_send_packet(codec, pkt) < 0 || avcodec_receive_frame(codec, frame) < 0) continue;
                if (frame->pts != AV_NOPTS_VALUE && frame->format == codec->sample_fmt && frame->sample_rate == clip.rate &&
                    frame->ch_layout.nb_channels == codec->ch_layout.nb_channels && frame->nb_samples <= 16384) {
                    frameStart = std::max<int64_t>(0, offsets[packetIndex - 1]);
                    auto *dst = reinterpret_cast<uint8_t *>(decoded.data());
                    samples = swr_convert(swr, &dst, frame->nb_samples, const_cast<const uint8_t **>(frame->extended_data), frame->nb_samples);
                }
                av_frame_unref(frame);
            }
            if (stop.stop_requested()) return;
            clip.ready[target].store(true, std::memory_order_release);
            next = target + 1;
        }
    }

    std::shared_ptr<Clip> decode(Input &in, bool streamMusic = false) {
        auto *buf = static_cast<uint8_t *>(av_malloc(32768));
        if (!buf) return {};
        io = avio_alloc_context(buf, 32768, 0, &in, Input::read, nullptr, in.length ? Input::seek : nullptr);
        if (!io) { av_free(buf); return {}; }
        fmt = avformat_alloc_context();
        if (!fmt) return {};
        fmt->pb = io;
        fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
        fmt->max_streams = 32;
        fmt->probesize = 1024 * 1024;
        if (avformat_open_input(&fmt, nullptr, nullptr, nullptr) < 0 ||
            avformat_find_stream_info(fmt, nullptr) < 0) return {};
        const AVCodec *decoder = nullptr;
        int idx = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0);
        if (idx < 0 || !decoder) return {};
        auto *params = fmt->streams[idx]->codecpar;
        codec = avcodec_alloc_context3(decoder);
        if (!codec || avcodec_parameters_to_context(codec, params) < 0) return {};
        codec->pkt_timebase = fmt->streams[idx]->time_base;
        if (avcodec_open2(codec, decoder, nullptr) < 0) return {};
        auto clip = std::make_shared<Clip>();
        clip->rate = codec->sample_rate;
        if (clip->rate < 1000 || clip->rate > 384000 || codec->ch_layout.nb_channels < 1 ||
            codec->ch_layout.nb_channels > 32) return {};
        clip->channels = std::min(codec->ch_layout.nb_channels, 2);
        clip->bitrate = int((params->bit_rate > 0 ? params->bit_rate : fmt->bit_rate) / 1000);
        const char *name = fmt->iformat->name;
        clip->type = !strcmp(name, "wav") ? 0x50001 : !strcmp(name, "ogg") ? 0x10002 :
                     params->codec_id == AV_CODEC_ID_MP3 ? 0x10005 : 0x10000;
        AVChannelLayout out{};
        av_channel_layout_default(&out, clip->channels);
        int status = swr_alloc_set_opts2(&swr, &out, AV_SAMPLE_FMT_FLT, clip->rate,
                                         &codec->ch_layout, codec->sample_fmt, clip->rate, 0, nullptr);
        av_channel_layout_uninit(&out);
        if (status < 0 || swr_init(swr) < 0) return {};
        frame = av_frame_alloc();
        packet = av_packet_alloc();
        if (!frame || !packet) return {};
        if (streamMusic && in.length > 0 && in.length <= 96 * 1024 * 1024 && fmt->duration > 10 * AV_TIME_BASE &&
            (params->codec_id == AV_CODEC_ID_MP3 || params->codec_id == AV_CODEC_ID_VORBIS ||
             params->codec_id == AV_CODEC_ID_PCM_S16LE)) {
            auto job = std::make_unique<Decoder>();
            if (!indexTrack(idx, *clip)) {
                if (Input::seek(&in, 0, SEEK_SET) < 0) return {};
                return job->decode(in);
            }
            clip->pages = std::make_unique_for_overwrite<float[]>(clip->length * clip->channels);
            clip->ready = std::make_unique<std::atomic<bool>[]>((clip->length + Clip::page_size - 1) / Clip::page_size);
            std::swap(job->codec, codec);
            std::swap(job->swr, swr);
            std::swap(job->frame, frame);
            job->packets.swap(packets);
            job->offsets.swap(offsets);
            clip->worker = std::jthread([job = std::move(job), output = clip.get()](std::stop_token stop) {
                job->fillPages(*output, stop);
            });
            return clip;
        }
        // Bound each decode, including malformed files with untrustworthy duration fields.
        constexpr size_t max_samples = 256ull * 1024 * 1024;
        if (fmt->duration > 0) {
            double count = double(fmt->duration) / AV_TIME_BASE * clip->rate * clip->channels;
            clip->pcm.reserve(size_t(std::min(count + 16384, 32000000.0)));
        }
        for (;;) {
            bool done = av_read_frame(fmt, packet) < 0;
            if (done || packet->stream_index == idx) {
                int sent = avcodec_send_packet(codec, done ? nullptr : packet);
                while (sent >= 0 && avcodec_receive_frame(codec, frame) >= 0) {
                    if (frame->sample_rate != clip->rate || frame->format != codec->sample_fmt ||
                        frame->ch_layout.nb_channels != codec->ch_layout.nb_channels) return {};
                    size_t start = clip->pcm.size(), size = size_t(frame->nb_samples) * clip->channels;
                    if (size > max_samples - start) return {};
                    clip->pcm.resize(start + size);
                    auto *dst = reinterpret_cast<uint8_t *>(clip->pcm.data() + start);
                    int count = swr_convert(swr, &dst, frame->nb_samples,
                                            const_cast<const uint8_t **>(frame->extended_data), frame->nb_samples);
                    if (count < 0) return {};
                    clip->pcm.resize(start + size_t(count) * clip->channels);
                    av_frame_unref(frame);
                }
            }
            av_packet_unref(packet);
            if (done) break;
        }
        if (clip->pcm.empty()) return {};
        return clip;
    }
};
}

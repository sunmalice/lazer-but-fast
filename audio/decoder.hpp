// MIT. Audio decoding is independent of the client's bundled FFmpeg video libraries.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <vector>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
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
    int64_t frames() const { return pcm.size() / channels; }
    float at(int64_t index, int ch) const { return pcm[index * channels + (channels == 1 ? 0 : ch)]; }
};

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

    std::shared_ptr<Clip> decode(Input &in) {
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

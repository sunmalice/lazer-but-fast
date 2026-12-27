// MIT. Deterministic buffer tests. No audio device or game profile required.
#include "bridge.cpp"
#include <cassert>
#include <fstream>
#include <iostream>

static std::shared_ptr<Clip> impulse() {
    auto pcm = std::make_shared<Clip>();
    pcm->rate = hz;
    pcm->channels = 1;
    pcm->pcm.resize(hz);
    pcm->pcm[0] = .25f;
    return pcm;
}

static void testMusicBuffer() {
    int bus = BASS_Mixer_StreamCreate(hz, 2, 0);
    int song = addVoice(impulse(), false, 0);
    int hit = addVoice(impulse(), true, 0);
    BASS_Mixer_StreamAddChannel(bus, song, 0);
    BASS_Mixer_StreamAddChannel(bus, hit, 0);
    float out[block * 2]{};
    auto &v = *voice(song);

    // Check device changes and simultaneous attacks on a shared output bus.
    setMusicPeriod(64);
    LazerGameplayMusicBuffer(song, 10);
    LazerGameplayMusicBuffer(hit, 10);
    assert(!voice(hit)->music);
    for (int periodFrames : {64, 128, 256, 512, 0, 64}) {
        setMusicPeriod(periodFrames);
        v.seek(0);
        voice(hit)->seek(0);
        int target = periodFrames > 0 ? std::max(0, 256 - periodFrames) : 0;
        assert((v.music ? v.music->frames : 0) == target);
        mix(out, block, 2.);
        for (int i = 0; i < block; ++i) {
            float expected = (i == 0 ? .25f : 0) + (i == target ? .25f : 0);
            assert(out[2 * i] == expected && out[2 * i + 1] == expected);
        }
        assert(std::abs(v.audible(2. + 120. / hz) - 120) < .001);
    }
    BASS_StreamFree(hit);

    // Real seeks discard previously prepared samples, ordinary pauses retain them.
    v.seek(0);
    mix(out, 64, 3.);
    v.seek(1000);
    mix(out, block, 4.);
    assert(std::all_of(out, out + block * 2, [](float x) { return x == 0; }));
    v.seek(0);
    mix(out, 64, 5.);
    BASS_Mixer_ChannelFlags(song, pause_bit, pause_bit);
    mix(out, 256, 6.);
    assert(v.pos == 64 && v.music->cursor == 64);
    BASS_Mixer_ChannelFlags(song, 0, pause_bit);
    mix(out, 256, 7.);
    assert(out[2 * 128] == .25f);

    // Drain the final frame on a non-aligned boundary before reporting completion.
    v.clip->pcm.back() = .125f;
    v.seek(hz - 3);
    mix(out, 64, 8.);
    assert(v.ended && v.hasTail() && v.active() && !v.completed(9.));
    mix(out, 130, 8. + 64. / hz);
    assert(v.active() && v.music->tail == 1);
    mix(out, 64, 8. + 194. / hz);
    assert(out[0] == .125f && !v.active() && v.completed(9.));
    assert(std::abs(v.endTime - 8. - 195. / hz) < 1e-8);
    v.seek(0);
    LazerGameplayMusicBuffer(song, 0);
    mix(out, 64, 10.);
    assert(out[0] == .25f && !v.music);
    BASS_StreamFree(song);
    BASS_StreamFree(bus);
    setMusicPeriod(0);
}

int main(int argc, char **argv) {
    testMusicBuffer();
    // A 600 ms output deficit in two seconds must appear in diagnostics.
    OutputWindow w;
    w.observe(1, 120, 10.);
    assert(w.elapsedMs == 0 && w.submittedMs == 0);
    w.observe(1, 120 + 2 * hz, 12.);
    assert(w.elapsedMs == 2000 && w.submittedMs == 2000);
    w.observe(1, 120 + 2 * hz + 67200, 14.);
    assert(w.elapsedMs - w.submittedMs == 600);
    w.observe(2, 200000, 30.);
    assert(w.elapsedMs == 0 && w.submittedMs == 0);

    // Decode test tones supplied by test.sh through the same memory path as samples.
    for (int i = 1; i < argc; ++i) {
        std::ifstream file(argv[i], std::ios::binary);
        std::vector<uint8_t> data(std::istreambuf_iterator<char>(file), {});
        Input input{data.data(), int64_t(data.size())};
        if (std::string_view(argv[i]).starts_with("indexed.")) {
            auto reference = Decoder().decode(input);
            input.pos = 0;
            auto indexed = Decoder().decode(input, true);
            assert(reference && indexed && indexed->pages && indexed->worker.joinable());
            indexed->request(indexed->frames() * 7 / 10);
            indexed->worker.join();
            assert(reference->frames() == indexed->frames() && reference->channels == indexed->channels);
            for (int64_t j = 0; j < indexed->frames(); ++j) {
                assert(indexed->available(j));
                for (int c = 0; c < indexed->channels; ++c)
                    assert(std::abs(indexed->at(j, c) - reference->at(j, c)) < 0.00001f);
            }
            // Drop a partially-loaded track just as menu navigation would.
            input.pos = 0;
            auto cancelled = Decoder().decode(input, true);
            assert(cancelled && cancelled->pages);
            cancelled->request(cancelled->frames() - 1);
            continue;
        }
        int id = decode(input, false, 256);
        if (std::string_view(argv[i]) == "test.wav") {
            auto fast = pcmSample(input);
            assert(fast && fast->pcm == voice(id)->clip->pcm);
            --input.length;
            assert(!pcmSample(input));
        }
        assert(id && voice(id)->clip->rate == hz);
        assert(std::abs(voice(id)->clip->frames() - hz) < 1200);
        float fft[512]{};
        assert(BASS_ChannelGetData(id,fft,int(0x80000002u)) > 0);
        assert(std::abs(std::max_element(fft,fft+512) - fft - 16) <= 1);
        assert(BASS_StreamFree(id));
    }
    const uint8_t invalid[]{0, 0, 0, 0};
    assert(!decode({invalid, sizeof invalid}, false, 0));

    auto pcm = impulse();
    int bus = BASS_Mixer_StreamCreate(hz, 2, 0);
    int a = addVoice(pcm, true, 0), b = addVoice(pcm, true, 0);
    BASS_Mixer_StreamAddChannel(bus, a, 0);
    BASS_Mixer_StreamAddChannel(bus, b, 0);
    voice(a)->pending = voice(b)->pending = true;
    voice(a)->requested = 1;
    voice(b)->requested = 1.000375;
    float out[block * 2]{};
    mix(out,128,2);
    assert(out[0] == .25f && out[1] == .25f && out[36] == .25f && out[37] == .25f);
    assert(hits == 2 && spaced == 1);
    // Two samples triggered at the same instant share the exact song frame.
    voice(a)->seek(0);
    voice(b)->seek(0);
    voice(a)->pending = voice(b)->pending = true;
    voice(a)->requested = voice(b)->requested = 2.5 + 17. / hz;
    mix(out, 64, 2.5);
    assert(out[0] == 0 && out[34] == .5f && out[35] == .5f);
    voice(a)->seek(0);
    voice(a)->pending = true;
    voice(a)->requested = 2.5;
    mix(out, 64, 2.51);
    assert(out[0] == .25f && !voice(a)->pending);
    // A delayed playfield sample must never push a concurrent immediate sample back.
    // 15 ms at 48 kHz, less one millisecond already spent in the event queue.
    for (int quantum : {32, 64, 128, 256, 512}) {
        voice(a)->seek(0);
        voice(b)->seek(0);
        LazerScheduleDelayed(a, .001, 15);
        LazerSchedule(b, 0);
        voice(a)->requested = 3. - .001;
        voice(b)->requested = 3.;
        constexpr int target = 14 * (hz / 1000);
        for (int i = 0; i <= target; i += quantum) {
            mix(out, quantum, 3. + i / double(hz));
            for (int j = 0; j < quantum; ++j) {
                float expected = i + j == 0 || i + j == target ? .25f : 0;
                assert(out[j * 2] == expected && out[j * 2 + 1] == expected);
            }
        }
    }
    voice(a)->seek(0);
    LazerScheduleDelayed(a, 0, 4);
    voice(a)->requested = 4.;
    mix(out, 192, 4.);
    assert(voice(a)->pos == 0 && voice(a)->delayFrames == 0);
    mix(out, 64, 4.01);
    assert(out[0] == .25f);
    voice(a)->seek(0);
    LazerScheduleDelayed(a, .05, 1000);
    assert(voice(a)->delayFrames == 40 * (hz / 1000));
    voice(a)->requested = 5. - .05;
    mix(out, 64, 5.);
    assert(out[0] == .25f); // already late
    voice(a)->seek(0);
    LazerScheduleDelayed(a, 0, 40);
    voice(a)->requested = 6.;
    mix(out, 64, 6.);
    assert(voice(a)->delayFrames > 0);
    BASS_Mixer_ChannelFlags(a, pause_bit, pause_bit);
    mix(out, block, 6.05);
    assert(voice(a)->pos == 0);
    LazerSchedule(a, 0);
    voice(a)->requested = 6.09;
    BASS_Mixer_ChannelFlags(a, 0, pause_bit);
    mix(out, 64, 6.1);
    assert(out[0] == .25f); // replay clears the old delay
    BASS_StreamFree(a);
    BASS_StreamFree(b);

    int id = addVoice(pcm, false, 0);
    auto &track = *voice(id);
    BASS_Mixer_StreamAddChannel(bus, id, 0);
    mix(out, 64, 2.);
    assert(std::abs(track.audible(2.) - 0.) < .001);
    assert(std::abs(track.audible(2.1) - 64.) < .001); // never predict unsubmitted samples
    // Reading the clock at callback time must use the previous span. The new
    // block starts one period later and is not yet audible.
    mix(out, 64, 2. + 64. / hz);
    assert(std::abs(track.audible(2. + 16. / hz) - 16.) < .001);
    assert(std::abs(track.audible(2. + 32. / hz) - 32.) < .001);
    assert(std::abs(track.audible(2. + 48. / hz) - 48.) < .001);
    assert(std::abs(track.audible(2.1) - 128.) < .001);
    track.seek(0);
    assert(track.audible(2.1) == 0);
    for (int i = 0; i < 160; ++i) mix(out, 32, 2.1 + i * 32. / hz);
    assert(std::abs(track.audible(2.1 + 320. / hz) - 320) < .001);
    track.seek(0);
    mix(out, 240, 2.005);
    assert(track.audible(2.003) == 0);
    assert(std::abs(track.audible(2.0075) - 120) < .001);
    assert(track.audible(2.015) == 240);
    assert(!BASS_ChannelSetPosition(id,hz * 2,0));
    assert(BASS_ChannelSetPosition(id, hz,0));
    assert(track.audible(2.008) == hz/2);
    track.setTempo(1.5);
    mix(out, 240, 3.);
    assert(track.pos == hz/2 + 360);
    track.setTempo(1);
    track.reverse = true;
    track.freq = .5;
    mix(out, 240, 4.);
    assert(track.pos == hz/2 + 240);
    track.reverse = false;
    track.freq = 1;
    track.seek(hz-2);
    track.flags |= loop_bit;
    track.restart = 100;
    mix(out, 8, 5.);
    assert(track.pos == 106 && !track.ended);
    track.seek(0);
    int fx = BASS_ChannelSetFX(bus,65555,0);
    struct { int type; float cutoff,gain,width,q; } low{0,800,0,0,.7f};
    assert(BASS_FXSetParameters(fx,&low));
    mix(out,128,6.);
    assert(out[0] > 0 && out[0] < .25f && out[2] > 0);
    BASS_ChannelRemoveFX(bus, fx);
    BASS_StreamFree(id);
    BASS_StreamFree(bus);
    std::cout << "Passed decoding, PCM samples, indexed playback, FFT, invalid data, fractional scheduling, delayed hitsounds, independent song buffering, output clock, seek, tempo, reverse, loop and filter tests\n";
}

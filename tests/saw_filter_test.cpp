/*
 * dev_embedded_host
 *
 * A CLAP test host for macOS and Linux, with an emulated handheld for the
 * clap.embedded-hardware extension.
 *
 * Copyright 2026, Paul Walker and Various authors, as described in the github
 * transaction log.
 *
 * This source repo is released under the MIT license.
 *
 * The source code and license are at https://github.com/baconpaul/dev_embedded_host
 */

#include "saw_filter_fakes.h"

#include "dsp.h"
#include "params.h"
#include "render.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <thread>
#include <vector>

using namespace sawfilter;
using namespace sawtest;

namespace
{
constexpr double kRate = 48000;

std::vector<float> renderNote(double cutoff, int key, uint32_t frames)
{
    Synth s;
    s.setSampleRate(kRate);
    auto v = defaultValues();
    v[0] = cutoff;
    v[1] = 0.0;
    s.snapParams(v);
    s.noteOn(key, 1.0, -1, 0, 0);
    std::vector<float> l(frames), r(frames);
    s.render(l.data(), r.data(), frames);
    return l;
}

struct Ended : VoiceListener
{
    std::vector<EndedVoice> voices;
    void voiceEnded(const EndedVoice &v) override { voices.push_back(v); }
};

double peak(const std::vector<float> &v)
{
    double p = 0;
    for (float s : v)
        p = std::max(p, (double)std::fabs(s));
    return p;
}

double paramValue(Plugin &p, clap_id id)
{
    double v = 0;
    p.ext<clap_plugin_params_t>(CLAP_EXT_PARAMS)->get_value(p.plugin, id, &v);
    return v;
}

void flush(Plugin &p, Events &in, Events &out)
{
    p.ext<clap_plugin_params_t>(CLAP_EXT_PARAMS)->flush(p.plugin, in.in(), out.out());
}

// rms of the first difference over rms: higher means brighter
double brightness(const std::vector<float> &v)
{
    std::vector<float> d(v.size() - 1);
    for (size_t i = 1; i < v.size(); ++i)
        d[i - 1] = v[i] - v[i - 1];
    return rms(d) / rms(v);
}

struct MemoryOut
{
    std::vector<uint8_t> data;
    clap_ostream_t stream{this, [](const clap_ostream_t *s, const void *buf, uint64_t size) {
                              auto *self = static_cast<MemoryOut *>(s->ctx);
                              auto *p = static_cast<const uint8_t *>(buf);
                              self->data.insert(self->data.end(), p, p + size);
                              return (int64_t)size;
                          }};
};

// hands out at most 5 bytes per read, as a slow stream might
struct MemoryIn
{
    std::vector<uint8_t> data;
    size_t pos{0};
    clap_istream_t stream{this, [](const clap_istream_t *s, void *buf, uint64_t size) {
                              auto *self = static_cast<MemoryIn *>(s->ctx);
                              size_t n = std::min<size_t>(
                                  {(size_t)size, (size_t)5, self->data.size() - self->pos});
                              std::memcpy(buf, self->data.data() + self->pos, n);
                              self->pos += n;
                              return (int64_t)n;
                          }};
};
} // namespace

TEST_CASE("saw filter: a held note makes sound")
{
    auto out = renderNote(0.8, 60, 9600);
    CHECK(rms(out, 480) > 0.05);
    for (float s : out)
        REQUIRE(std::fabs(s) < 2.f);
}

TEST_CASE("saw filter: a lower cutoff is darker")
{
    auto bright = renderNote(1.0, 48, 9600);
    auto dark = renderNote(0.3, 48, 9600);
    INFO("bright " << brightness(bright) << " dark " << brightness(dark));
    CHECK(brightness(dark) < 0.5 * brightness(bright));
}

TEST_CASE("saw filter: release decays to silence and ends the voice")
{
    Synth s;
    Ended ended;
    s.setListener(&ended);
    s.setSampleRate(kRate);
    auto v = defaultValues();
    v[2] = 0.1;
    s.snapParams(v);
    s.noteOn(64, 1.0, 7, 0, 3);
    std::vector<float> l(4800), r(4800);
    s.render(l.data(), r.data(), 4800);
    CHECK(rms(l) > 0.01);
    CHECK(s.heldKeys()[1] == 1ull << (64 - 64));

    s.release(-1, -1, 3, 64);
    CHECK(s.heldKeys()[1] == 0);
    for (int i = 0; i < 10 && ended.voices.empty(); ++i)
        s.render(l.data(), r.data(), 4800);
    s.render(l.data(), r.data(), 4800);
    CHECK(rms(l) < 1e-5);
    REQUIRE(ended.voices.size() == 1);
    CHECK(ended.voices[0].key == 64);
    CHECK(ended.voices[0].noteId == 7);
    CHECK(ended.voices[0].channel == 3);
    CHECK(ended.voices[0].time < 4800);
}

TEST_CASE("saw filter: more than eight notes steal voices")
{
    Synth s;
    Ended ended;
    s.setListener(&ended);
    s.setSampleRate(kRate);
    for (int k = 0; k < 10; ++k)
        s.noteOn(50 + k, 1.0, -1, 0, 0);
    auto held = s.heldKeys();
    CHECK(std::popcount(held[0]) == Synth::kVoices);
    REQUIRE(ended.voices.size() == 2);
    CHECK(ended.voices[0].key == 50);
    CHECK(ended.voices[1].key == 51);
}

TEST_CASE("saw filter: note off and choke honour every wildcard")
{
    Synth s;
    Ended ended;
    s.setListener(&ended);
    s.setSampleRate(kRate);
    auto heldCount = [&] {
        auto h = s.heldKeys();
        return std::popcount(h[0]) + std::popcount(h[1]);
    };
    s.noteOn(60, 1.0, 1, 0, 0);
    s.noteOn(62, 1.0, 2, 0, 1);
    s.noteOn(64, 1.0, 3, 1, 0);
    s.noteOn(66, 1.0, 0, 0, Synth::kInternalChannel);
    REQUIRE(heldCount() == 4);

    // key -1 with a note id releases that note only
    s.release(2, -1, -1, -1);
    CHECK(heldCount() == 3);
    CHECK_FALSE(s.heldKeys()[0] & (1ull << 62));
    // a port narrows it
    s.release(-1, 0, -1, 64);
    CHECK(heldCount() == 3);
    s.release(-1, 1, -1, -1);
    CHECK(heldCount() == 2);
    // a wildcard channel leaves the plugin's own notes alone
    s.release(-1, -1, -1, -1);
    CHECK(heldCount() == 1);
    CHECK(s.heldKeys()[1] == 1ull << (66 - 64));
    CHECK(ended.voices.empty());

    // choke ends at once, tail or not, and reports it
    s.noteOn(70, 1.0, 9, 0, 2);
    s.choke(-1, -1, 2, -1);
    REQUIRE(ended.voices.size() == 1);
    CHECK(ended.voices[0].noteId == 9);
    CHECK(ended.voices[0].time == 0);
    s.choke(-1, -1, -1, -1);
    // the released voices still in their tails end now; the internal note is never reported
    CHECK(ended.voices.size() == 4);
    s.choke(-1, -1, Synth::kInternalChannel, -1);
    CHECK(ended.voices.size() == 4);
    std::vector<float> l(256), r(256);
    s.render(l.data(), r.data(), 256);
    CHECK(peak(l) == 0);
}

TEST_CASE("saw filter: full resonance on every voice stays below full scale")
{
    Synth s;
    s.setSampleRate(kRate);
    auto v = defaultValues();
    v[1] = 1.0;
    v[3] = kParams[3].max;
    for (double cutoff : {0.2, 0.35, 0.5}) {
        v[0] = cutoff;
        s.snapParams(v);
        s.reset();
        for (int k = 0; k < Synth::kVoices; ++k)
            s.noteOn(36 + 3 * k, 1.0, -1, 0, 0);
        std::vector<float> l(9600), r(9600);
        s.render(l.data(), r.data(), 9600);
        INFO("cutoff " << cutoff << " peak " << peak(l));
        CHECK(peak(l) <= 1.0);
        CHECK(rms(l) > 0.05);
    }
}

TEST_CASE("saw filter: param text round trips")
{
    CHECK(formatValue(kCutoff, kParams[0].def) == "2.00 kHz");
    double v = 0;
    REQUIRE(parseValue(kCutoff, "2.00 kHz", v));
    CHECK(v == Catch::Approx(kParams[0].def).margin(1e-4));
    REQUIRE(parseValue(kCutoff, "440", v));
    CHECK(cutoffHz(v) == Catch::Approx(440).margin(0.01));
    REQUIRE(parseValue(kRelease, "250 ms", v));
    CHECK(v == Catch::Approx(0.25));
    REQUIRE(parseValue(kResonance, "50 %", v));
    CHECK(v == Catch::Approx(0.5));
    // resonance is shown as a percentage, so bare numbers are percent too
    REQUIRE(parseValue(kResonance, "1", v));
    CHECK(v == Catch::Approx(0.01));
    REQUIRE(parseValue(kResonance, "2", v));
    CHECK(v == Catch::Approx(0.02));
    REQUIRE(parseValue(kResonance, "0.5", v));
    CHECK(v == Catch::Approx(0.005));
    REQUIRE(parseValue(kVolume, "-100", v));
    CHECK(v == -60);
    CHECK_FALSE(parseValue(kVolume, "loud", v));
    CHECK_FALSE(parseValue(99, "1", v));
}

TEST_CASE("saw filter: state round trips through clap.state")
{
    Plugin a;
    a.impl->editOnce(0, 0.25);
    a.impl->editOnce(3, -20.0);
    auto *state = a.ext<clap_plugin_state_t>(CLAP_EXT_STATE);
    REQUIRE(state);
    MemoryOut out;
    REQUIRE(state->save(a.plugin, &out.stream));

    Plugin b;
    MemoryIn in{out.data};
    REQUIRE(b.ext<clap_plugin_state_t>(CLAP_EXT_STATE)->load(b.plugin, &in.stream));
    auto *params = b.ext<clap_plugin_params_t>(CLAP_EXT_PARAMS);
    double v = 0;
    REQUIRE(params->get_value(b.plugin, kCutoff, &v));
    CHECK(v == 0.25);
    REQUIRE(params->get_value(b.plugin, kVolume, &v));
    CHECK(v == -20.0);
    REQUIRE(params->get_value(b.plugin, kRelease, &v));
    CHECK(v == kParams[2].def);
    CHECK(b.host.rescans == 1);
    CHECK(b.host.flushRequests == 1);
}

TEST_CASE("saw filter: short, foreign and newer state is refused")
{
    auto full = saveState([] {
        auto v = defaultValues();
        v[1] = 0.9;
        v[2] = 2.0;
        return v;
    }());
    Values v;
    REQUIRE(loadState(full.data(), full.size(), v));
    CHECK(v[1] == 0.9);
    CHECK(v[2] == 2.0);
    // cut inside the third pair, or inside the header
    CHECK_FALSE(loadState(full.data(), 12 + 12 + 12 + 5, v));
    CHECK_FALSE(loadState(full.data(), full.size() - 1, v));
    CHECK_FALSE(loadState(full.data(), 4, v));
    CHECK_FALSE(loadState(full.data(), 11, v));
    CHECK(v == defaultValues());
    uint8_t junk[16] = {'J', 'U', 'N', 'K'};
    CHECK_FALSE(loadState(junk, sizeof(junk), v));
    CHECK_FALSE(loadState(nullptr, 0, v));

    // a version from the future, or none, is not ours to guess at
    auto newer = full;
    newer[4] = 2;
    CHECK_FALSE(loadState(newer.data(), newer.size(), v));
    auto zero = full;
    zero[4] = 0;
    CHECK_FALSE(loadState(zero.data(), zero.size(), v));
    // a count the bytes cannot hold
    auto counted = full;
    counted[8] = 200;
    CHECK_FALSE(loadState(counted.data(), counted.size(), v));

    // out of range values are clamped
    auto wild = saveState([] {
        auto v = defaultValues();
        v[3] = 100.0;
        return v;
    }());
    REQUIRE(loadState(wild.data(), wild.size(), v));
    CHECK(v[3] == kParams[3].max);
}

TEST_CASE("saw filter: clap.state refuses a truncated or oversized stream")
{
    Plugin a;
    a.impl->editOnce(0, 0.25);
    MemoryOut out;
    REQUIRE(a.ext<clap_plugin_state_t>(CLAP_EXT_STATE)->save(a.plugin, &out.stream));

    Plugin b;
    auto *state = b.ext<clap_plugin_state_t>(CLAP_EXT_STATE);
    MemoryIn cut{std::vector<uint8_t>(out.data.begin(), out.data.end() - 3)};
    CHECK_FALSE(state->load(b.plugin, &cut.stream));
    // a long stream is not cut short and read as far as it goes
    auto big = out.data;
    big.resize(kMaxStateBytes + 1000, 0);
    MemoryIn longer{big};
    CHECK_FALSE(state->load(b.plugin, &longer.stream));
    CHECK(paramValue(b, kCutoff) == kParams[0].def);
    CHECK(b.host.rescans == 0);
}

TEST_CASE("saw filter: plays clap notes and reports host param changes to the main thread")
{
    Plugin p;
    p.activate();
    Events in, out;
    in.add(noteEvent(CLAP_EVENT_NOTE_ON, 57, 100));
    clap_event_param_value_t pv{};
    pv.header.size = sizeof(pv);
    pv.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    pv.header.type = CLAP_EVENT_PARAM_VALUE;
    pv.header.time = 200;
    pv.param_id = kResonance;
    pv.value = 0.75;
    in.add(pv);
    p.process(1024, in, out);
    CHECK(p.constantMask == 0);
    CHECK(rms(p.left, 0) > 0.01);
    // silent until the note at frame 100
    CHECK(rms(std::vector<float>(p.left.begin(), p.left.begin() + 100)) == 0);
    CHECK(p.left == p.right);
    CHECK(p.host.callbackRequests == 1);

    p.plugin->on_main_thread(p.plugin);
    double v = 0;
    p.ext<clap_plugin_params_t>(CLAP_EXT_PARAMS)->get_value(p.plugin, kResonance, &v);
    CHECK(v == 0.75);
    CHECK(p.impl->heldKeys()[0] == 1ull << 57);
    CHECK(p.impl->level() > 0.01f);

    in.clear();
    in.add(noteEvent(CLAP_EVENT_NOTE_OFF, 57));
    p.process(256, in, out);
    CHECK(p.impl->heldKeys()[0] == 0);
}

TEST_CASE("saw filter: plays midi notes")
{
    Plugin p;
    p.activate();
    Events in, out;
    clap_event_midi_t m{};
    m.header.size = sizeof(m);
    m.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    m.header.type = CLAP_EVENT_MIDI;
    m.data[0] = 0x90;
    m.data[1] = 62;
    m.data[2] = 100;
    in.add(m);
    p.process(1024, in, out);
    CHECK(rms(p.left) > 0.01);
    CHECK(p.impl->heldKeys()[0] == 1ull << 62);
}

TEST_CASE("saw filter: gui edits leave as gestures through flush")
{
    Plugin p;
    p.impl->beginEdit(0);
    p.impl->edit(0, 0.5);
    p.impl->endEdit(0);
    CHECK(p.host.flushRequests == 3);

    Events in, out;
    p.ext<clap_plugin_params_t>(CLAP_EXT_PARAMS)->flush(p.plugin, in.in(), out.out());
    REQUIRE(out.list.size() == 3);
    auto begin = out.find<clap_event_param_gesture_t>(0, CLAP_EVENT_PARAM_GESTURE_BEGIN);
    auto value = out.find<clap_event_param_value_t>(0, CLAP_EVENT_PARAM_VALUE);
    auto end = out.find<clap_event_param_gesture_t>(0, CLAP_EVENT_PARAM_GESTURE_END);
    REQUIRE(begin.size() == 1);
    REQUIRE(value.size() == 1);
    REQUIRE(end.size() == 1);
    CHECK(value[0]->param_id == kCutoff);
    CHECK(value[0]->value == 0.5);
    CHECK(p.impl->audioValues()[0] == 0.5);
}

TEST_CASE("saw filter: main thread edits leave through process while active")
{
    Plugin p;
    p.activate();
    p.impl->editOnce(2, 1.5);
    Events in, out;
    p.process(64, in, out);
    auto value = out.find<clap_event_param_value_t>(0, CLAP_EVENT_PARAM_VALUE);
    REQUIRE(value.size() == 1);
    CHECK(value[0]->param_id == kRelease);
    CHECK(value[0]->value == 1.5);
}

TEST_CASE("saw filter: activate takes in what a flush changed while inactive")
{
    Plugin p;
    Events in, out;
    in.add(paramEvent(kResonance, 0.8));
    flush(p, in, out);
    p.activate();
    CHECK(p.impl->audioValues()[1] == 0.8);
    CHECK(paramValue(p, kResonance) == 0.8);

    MemoryOut saved;
    REQUIRE(p.ext<clap_plugin_state_t>(CLAP_EXT_STATE)->save(p.plugin, &saved.stream));
    Values v;
    REQUIRE(loadState(saved.data.data(), saved.data.size(), v));
    CHECK(v[1] == 0.8);
}

TEST_CASE("saw filter: a stalled main thread loses no host automation")
{
    Plugin p;
    p.activate();
    Events in, out;
    // far more blocks of automation than the old queue held, with no main thread pass
    for (int i = 0; i < 2000; ++i) {
        in.clear();
        in.add(paramEvent(kCutoff, i / 2000.0));
        in.add(paramEvent(kVolume, -60.0 + i * 0.01));
        p.process(32, in, out);
    }
    CHECK(paramValue(p, kCutoff) == 1999 / 2000.0);
    CHECK(paramValue(p, kVolume) == Catch::Approx(-60.0 + 1999 * 0.01));
}

TEST_CASE("saw filter: a stalled audio thread loses no edit and keeps gestures balanced")
{
    Plugin p;
    p.activate();
    for (int i = 0; i < 2000; ++i)
        p.impl->editOnce(0, (i % 2 ? 0.1 : 0.2) + i * 1e-4);
    p.impl->beginEdit(3);
    p.impl->edit(3, -30);
    Events in, out;
    p.process(64, in, out);
    auto begins = out.find<clap_event_param_gesture_t>(0, CLAP_EVENT_PARAM_GESTURE_BEGIN);
    auto values = out.find<clap_event_param_value_t>(0, CLAP_EVENT_PARAM_VALUE);
    auto ends = out.find<clap_event_param_gesture_t>(0, CLAP_EVENT_PARAM_GESTURE_END);
    REQUIRE(begins.size() == 2);
    REQUIRE(values.size() == 2);
    REQUIRE(ends.size() == 1);
    CHECK(values[0]->param_id == kCutoff);
    CHECK(values[0]->value == Catch::Approx(0.1 + 1999e-4));
    CHECK(ends[0]->param_id == kCutoff);
    CHECK(p.impl->audioValues()[0] == values[0]->value);
    CHECK(p.impl->audioValues()[3] == -30);

    // the open gesture closes once the drag ends
    p.impl->endEdit(3);
    out.clear();
    p.process(64, in, out);
    ends = out.find<clap_event_param_gesture_t>(0, CLAP_EVENT_PARAM_GESTURE_END);
    REQUIRE(ends.size() == 1);
    CHECK(ends[0]->param_id == kVolume);
    CHECK(out.find<clap_event_param_gesture_t>(0, CLAP_EVENT_PARAM_GESTURE_BEGIN).empty());
}

TEST_CASE("saw filter: a loaded state wins over automation from before it")
{
    auto stateWith = [](double resonance) {
        auto v = defaultValues();
        v[1] = resonance;
        return saveState(v);
    };
    Plugin p;
    p.activate();
    Events in, out;
    // the audio side applies automation the main thread has not taken in yet
    in.add(paramEvent(kResonance, 0.9));
    p.process(64, in, out);

    MemoryIn state{stateWith(0.2)};
    REQUIRE(p.ext<clap_plugin_state_t>(CLAP_EXT_STATE)->load(p.plugin, &state.stream));
    CHECK(paramValue(p, kResonance) == 0.2);
    in.clear();
    p.process(64, in, out);
    CHECK(p.impl->audioValues()[1] == 0.2);
    p.plugin->on_main_thread(p.plugin);
    CHECK(paramValue(p, kResonance) == 0.2);

    // automation after the load is taken in on both sides
    in.add(paramEvent(kResonance, 0.6));
    p.process(64, in, out);
    CHECK(p.impl->audioValues()[1] == 0.6);
    CHECK(paramValue(p, kResonance) == 0.6);

    // and a load while not processing reaches the audio side through flush
    MemoryIn again{stateWith(0.4)};
    REQUIRE(p.ext<clap_plugin_state_t>(CLAP_EXT_STATE)->load(p.plugin, &again.stream));
    in.clear();
    flush(p, in, out);
    CHECK(p.impl->audioValues()[1] == 0.4);
}

TEST_CASE("saw filter: param sync across two threads")
{
    ParamSync sync;
    constexpr int kEdits = 20000;
    std::atomic<bool> done{false};
    int begins = 0, ends = 0, open = 0;
    bool nested = false;
    Values audio = defaultValues();
    auto take = [&] {
        auto m = sync.takeFromMain();
        for (int i = 0; i < kNumParams; ++i) {
            auto bit = 1u << i;
            if (m.apply & bit)
                audio[(size_t)i] = m.values[(size_t)i];
            if (m.begin & bit) {
                ++begins;
                nested |= (open & bit) != 0;
                open |= bit;
            }
            if (m.value & bit)
                nested |= !(open & bit) && !(m.end & bit) && !(m.begin & bit);
            if (m.end & bit) {
                ++ends;
                open &= ~bit;
            }
        }
    };
    std::thread audioThread([&] {
        int n = 0;
        while (!done.load()) {
            take();
            sync.reportHostChange(1, ++n);
        }
        take();
    });
    Values seen = defaultValues();
    for (int i = 1; i <= kEdits; ++i) {
        sync.beginGesture(0);
        sync.edit(0, i);
        sync.endGesture(0);
        sync.takeHostChanges(seen);
    }
    done = true;
    audioThread.join();
    CHECK(audio[0] == kEdits);
    CHECK(begins == ends);
    CHECK(begins >= 1);
    CHECK(open == 0);
    CHECK_FALSE(nested);
    sync.takeHostChanges(seen);
    CHECK(seen[1] > 0);
}

TEST_CASE("saw filter: every voice that ends in a block is reported")
{
    Plugin p;
    p.activate();
    Events in, out;
    // twenty notes steal twelve voices, then a choke of everything ends the last eight
    for (int i = 0; i < 20; ++i) {
        auto ev = noteEvent(CLAP_EVENT_NOTE_ON, (int16_t)(40 + i), (uint32_t)i);
        ev.note_id = 100 + i;
        in.add(ev);
    }
    in.add(noteEvent(CLAP_EVENT_NOTE_CHOKE, -1, 50));
    p.process(256, in, out);
    auto ends = out.find<clap_event_note_t>(0, CLAP_EVENT_NOTE_END);
    REQUIRE(ends.size() == 20);
    std::vector<int32_t> ids;
    uint32_t last = 0;
    for (auto *e : ends) {
        ids.push_back(e->note_id);
        CHECK(e->header.time >= last);
        CHECK(e->header.time < 256);
        last = e->header.time;
    }
    std::sort(ids.begin(), ids.end());
    for (int i = 0; i < 20; ++i)
        CHECK(ids[(size_t)i] == 100 + i);
    CHECK(rms(std::vector<float>(p.left.begin() + 60, p.left.end())) == 0);
}

TEST_CASE("saw filter: a note off finds its note by id and leaves the rest")
{
    Plugin p;
    p.activate();
    Events in, out;
    auto a = noteEvent(CLAP_EVENT_NOTE_ON, 60);
    a.note_id = 1;
    auto b = noteEvent(CLAP_EVENT_NOTE_ON, 62);
    b.note_id = 2;
    in.add(a);
    in.add(b);
    p.process(64, in, out);
    CHECK(p.impl->heldKeys()[0] == ((1ull << 60) | (1ull << 62)));

    in.clear();
    auto off = noteEvent(CLAP_EVENT_NOTE_OFF, -1);
    off.note_id = 2;
    off.channel = -1;
    in.add(off);
    p.process(64, in, out);
    CHECK(p.impl->heldKeys()[0] == 1ull << 60);
}

TEST_CASE("saw filter: remote controls page")
{
    Plugin p;
    auto *rc = p.ext<clap_plugin_remote_controls_t>(CLAP_EXT_REMOTE_CONTROLS);
    REQUIRE(rc);
    REQUIRE(rc->count(p.plugin) == 1);
    clap_remote_controls_page_t page{};
    REQUIRE(rc->get(p.plugin, 0, &page));
    CHECK(std::string(page.page_name) == "Main");
    CHECK(page.param_ids[0] == kCutoff);
    CHECK(page.param_ids[3] == kVolume);
    CHECK(page.param_ids[4] == CLAP_INVALID_ID);
    CHECK(page.param_ids[7] == CLAP_INVALID_ID);
}

TEST_CASE("saw filter: renders the display and the gui")
{
    auto countNot = [](const deh::Canvas &c, deh::Color col) {
        int n = 0;
        for (int y = 0; y < c.height(); ++y)
            for (int x = 0; x < c.width(); ++x)
                n += c.pixel(x, y) != col;
        return n;
    };

    DisplayState s;
    s.held[0] = 1ull << 60;
    for (int i = 0; i < kScopeSamples; ++i)
        s.scope[(size_t)i] = 0.5f * std::sin(i * 0.1f);
    s.level = 0.5f;

    deh::Canvas c(640, 480);
    renderDisplay(c, s);
    auto background = c.pixel(0, 0);
    CHECK(background != 0);
    CHECK(countNot(c, background) > 640 * 480 / 10);

    // the selected row has a highlight; probe above its text
    auto probe = [&](int selected) {
        s.selected = selected;
        renderDisplay(c, s);
        return c.pixel(2 * 160, 2 * (45 + 2));
    };
    CHECK(probe(1) != probe(0));
    CHECK(probe(0) == background);

    // a 320x240 screen draws the same at scale 1
    deh::Canvas small(320, 240);
    renderDisplay(small, s);
    CHECK(countNot(small, small.pixel(0, 0)) > 320 * 240 / 10);

    deh::Canvas g(kGuiWidth, kGuiHeight);
    GuiState gs;
    renderGui(g, gs);
    int arc = 0;
    for (int y = 0; y < g.height(); ++y)
        for (int x = 0; x < g.width(); ++x)
            arc += g.pixel(x, y) == paramColour(0);
    CHECK(arc > 100);
    CHECK(guiKnobRect(2).contains(300, 108));
}

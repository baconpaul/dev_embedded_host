#include "saw_filter_fakes.h"

#include "dsp.h"
#include "params.h"
#include "render.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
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
    s.setSampleRate(kRate);
    auto v = defaultValues();
    v[2] = 0.1;
    s.snapParams(v);
    s.noteOn(64, 1.0, 7, 0, 3);
    std::vector<float> l(4800), r(4800);
    s.render(l.data(), r.data(), 4800);
    CHECK(rms(l) > 0.01);
    CHECK(s.heldKeys()[1] == 1ull << (64 - 64));

    s.noteOff(64, 3);
    CHECK(s.heldKeys()[1] == 0);
    for (int i = 0; i < 10; ++i)
        s.render(l.data(), r.data(), 4800);
    CHECK(rms(l) < 1e-5);
    CHECK(s.activeVoices() == 0);
    EndedVoice ended[4];
    REQUIRE(s.takeEnded(ended, 4) == 1);
    CHECK(ended[0].key == 64);
    CHECK(ended[0].noteId == 7);
    CHECK(ended[0].channel == 3);
}

TEST_CASE("saw filter: more than eight notes steal voices")
{
    Synth s;
    s.setSampleRate(kRate);
    for (int k = 0; k < 10; ++k)
        s.noteOn(50 + k, 1.0, -1, 0, 0);
    CHECK(s.activeVoices() == Synth::kVoices);
    EndedVoice ended[4];
    CHECK(s.takeEnded(ended, 4) == 2);
    CHECK(ended[0].key == 50);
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
}

TEST_CASE("saw filter: short and foreign state")
{
    auto full = saveState([] {
        auto v = defaultValues();
        v[1] = 0.9;
        v[2] = 2.0;
        return v;
    }());
    Values v;
    // cut inside the third pair: the first two survive, the rest are defaults
    REQUIRE(loadState(full.data(), 12 + 12 + 12 + 5, v));
    CHECK(v[1] == 0.9);
    CHECK(v[2] == kParams[2].def);
    REQUIRE(loadState(full.data(), 4, v));
    CHECK(v == defaultValues());
    uint8_t junk[16] = {'J', 'U', 'N', 'K'};
    CHECK_FALSE(loadState(junk, sizeof(junk), v));
    CHECK_FALSE(loadState(nullptr, 0, v));

    // out of range values are clamped
    auto wild = saveState([] {
        auto v = defaultValues();
        v[3] = 100.0;
        return v;
    }());
    REQUIRE(loadState(wild.data(), wild.size(), v));
    CHECK(v[3] == kParams[3].max);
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
    CHECK(p.impl->audioValues[0] == 0.5);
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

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

#include "core/plugin_instance.h"
#include "core/poll_main_loop.h"
#include "core/session.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstring>
#include <set>
#include <thread>
#include <vector>

using namespace deh;

namespace
{
// a poll loop which knows which timers and fds are still registered
struct CountingLoop : MainLoop
{
    PollMainLoop inner;
    std::set<TimerId> timers;
    std::set<int> fds;

    TimerId addTimer(uint32_t periodMs, std::function<void()> fn) override
    {
        auto id = inner.addTimer(periodMs, std::move(fn));
        timers.insert(id);
        return id;
    }
    void removeTimer(TimerId id) override
    {
        timers.erase(id);
        inner.removeTimer(id);
    }
    bool addFd(int fd, uint32_t flags, FdCallback fn) override
    {
        if (!inner.addFd(fd, flags, std::move(fn)))
            return false;
        fds.insert(fd);
        return true;
    }
    bool modifyFd(int fd, uint32_t flags) override { return inner.modifyFd(fd, flags); }
    bool removeFd(int fd) override
    {
        fds.erase(fd);
        return inner.removeFd(fd);
    }
    void post(std::function<void()> fn) override { inner.post(std::move(fn)); }
    void run() override { inner.run(); }
    void quit() override { inner.quit(); }
    bool isMainThread() const override { return inner.isMainThread(); }
};

struct Chunk
{
    uint32_t frames{0};
    std::vector<uint32_t> noteTimes;
    std::vector<int16_t> notePorts;
};

// a minimal plugin whose behaviour each test sets up
struct Fake
{
    clap_plugin_t plugin{};
    const clap_host_t *host{nullptr};

    bool initOk{true};
    bool timerInInit{false};
    bool unregisterInDestroy{false};
    bool nullParamsFunction{false};
    bool activateOk{true};
    uint32_t outputChannels{2};
    // the first note port speaks only midi 2, so notes go to the second
    uint32_t secondPortDialects{CLAP_NOTE_DIALECT_CLAP};
    std::atomic<bool> startOk{true};

    clap_id timer{CLAP_INVALID_ID};
    bool unregisterResult{false};
    std::atomic<int> activations{0}, deactivations{0}, starts{0}, stops{0}, processes{0};
    std::atomic<int> flushes{0}, destroys{0};
    std::atomic<uint32_t> activatedMaxFrames{0}, largestChunk{0}, largestBeforeActivate{0};
    std::thread::id mainThread{std::this_thread::get_id()};
    std::atomic<bool> lifecycleOffMain{false};
    std::vector<Chunk> chunks;
    std::vector<double> flushedValues;
};

Fake *&current()
{
    static Fake *f = nullptr;
    return f;
}

Fake &self(const clap_plugin_t *p)
{
    return *static_cast<Fake *>(p->plugin_data);
}

const clap_plugin_descriptor_t kDesc{
    CLAP_VERSION_INIT, "test.instance", "Instance Test", "Tester", "", "", "", "1.0", "", nullptr};

uint32_t paramsCount(const clap_plugin_t *)
{
    return 1;
}
bool paramsInfo(const clap_plugin_t *, uint32_t i, clap_param_info_t *info)
{
    *info = {};
    info->id = 1;
    info->max_value = 1;
    return i == 0;
}
bool paramsValue(const clap_plugin_t *, clap_id, double *v)
{
    *v = 0;
    return true;
}
bool paramsToText(const clap_plugin_t *, clap_id, double, char *, uint32_t)
{
    return false;
}
bool paramsFromText(const clap_plugin_t *, clap_id, const char *, double *)
{
    return false;
}
void paramsFlush(const clap_plugin_t *p, const clap_input_events_t *in,
                 const clap_output_events_t *)
{
    auto &f = self(p);
    ++f.flushes;
    for (uint32_t i = 0; i < in->size(in); ++i) {
        auto *ev = in->get(in, i);
        if (ev->type == CLAP_EVENT_PARAM_VALUE)
            f.flushedValues.push_back(
                reinterpret_cast<const clap_event_param_value_t *>(ev)->value);
    }
}
const clap_plugin_params_t kParams{paramsCount,  paramsInfo,     paramsValue,
                                   paramsToText, paramsFromText, paramsFlush};
const clap_plugin_params_t kBrokenParams{paramsCount,  paramsInfo, paramsValue,
                                         paramsToText, nullptr,    paramsFlush};

uint32_t audioCount(const clap_plugin_t *, bool isInput)
{
    return isInput ? 0 : 1;
}
bool audioGet(const clap_plugin_t *p, uint32_t i, bool isInput, clap_audio_port_info_t *info)
{
    *info = {};
    info->id = 0;
    info->channel_count = self(p).outputChannels;
    info->flags = CLAP_AUDIO_PORT_IS_MAIN;
    return i == 0 && !isInput;
}
const clap_plugin_audio_ports_t kAudioPorts{audioCount, audioGet};

uint32_t noteCount(const clap_plugin_t *, bool isInput)
{
    return isInput ? 2 : 0;
}
bool noteGet(const clap_plugin_t *p, uint32_t i, bool isInput, clap_note_port_info_t *info)
{
    *info = {};
    info->id = i;
    info->supported_dialects =
        i == 0 ? (uint32_t)CLAP_NOTE_DIALECT_MIDI2 : self(p).secondPortDialects;
    info->preferred_dialect = info->supported_dialects;
    return isInput && i < 2;
}
const clap_plugin_note_ports_t kNotePorts{noteCount, noteGet};

void onTimer(const clap_plugin_t *, clap_id) {}
const clap_plugin_timer_support_t kTimerSupport{onTimer};

const clap_host_timer_support_t *hostTimers(const Fake &f)
{
    return static_cast<const clap_host_timer_support_t *>(
        f.host->get_extension(f.host, CLAP_EXT_TIMER_SUPPORT));
}

void bind(Fake &f, const clap_host_t *host)
{
    f.host = host;
    auto &p = f.plugin;
    p.desc = &kDesc;
    p.plugin_data = &f;
    p.init = [](const clap_plugin_t *p) {
        auto &f = self(p);
        if (f.timerInInit)
            hostTimers(f)->register_timer(f.host, 10, &f.timer);
        return f.initOk;
    };
    p.destroy = [](const clap_plugin_t *p) {
        auto &f = self(p);
        ++f.destroys;
        if (f.unregisterInDestroy && f.timer != CLAP_INVALID_ID)
            f.unregisterResult = hostTimers(f)->unregister_timer(f.host, f.timer);
    };
    p.activate = [](const clap_plugin_t *p, double, uint32_t, uint32_t maxFrames) {
        auto &f = self(p);
        if (std::this_thread::get_id() != f.mainThread)
            f.lifecycleOffMain = true;
        if (!f.activateOk)
            return false;
        f.activatedMaxFrames = maxFrames;
        f.largestBeforeActivate = f.largestChunk.load();
        ++f.activations;
        return true;
    };
    p.deactivate = [](const clap_plugin_t *p) {
        auto &f = self(p);
        if (std::this_thread::get_id() != f.mainThread)
            f.lifecycleOffMain = true;
        ++f.deactivations;
    };
    p.start_processing = [](const clap_plugin_t *p) {
        auto &f = self(p);
        ++f.starts;
        return f.startOk.load();
    };
    p.stop_processing = [](const clap_plugin_t *p) { ++self(p).stops; };
    p.reset = [](const clap_plugin_t *) {};
    p.process = [](const clap_plugin_t *p, const clap_process_t *proc) -> clap_process_status {
        auto &f = self(p);
        ++f.processes;
        Chunk c;
        c.frames = proc->frames_count;
        if (c.frames > f.largestChunk)
            f.largestChunk = c.frames;
        auto *in = proc->in_events;
        for (uint32_t i = 0; i < in->size(in); ++i) {
            auto *ev = in->get(in, i);
            if (ev->space_id != CLAP_CORE_EVENT_SPACE_ID || ev->type != CLAP_EVENT_NOTE_ON)
                continue;
            c.noteTimes.push_back(ev->time);
            c.notePorts.push_back(reinterpret_cast<const clap_event_note_t *>(ev)->port_index);
        }
        if (f.chunks.size() < 64)
            f.chunks.push_back(std::move(c));
        return CLAP_PROCESS_CONTINUE;
    };
    p.get_extension = [](const clap_plugin_t *p, const char *id) -> const void * {
        auto &f = self(p);
        if (!std::strcmp(id, CLAP_EXT_PARAMS))
            return f.nullParamsFunction ? &kBrokenParams : &kParams;
        if (!std::strcmp(id, CLAP_EXT_AUDIO_PORTS))
            return &kAudioPorts;
        if (!std::strcmp(id, CLAP_EXT_NOTE_PORTS))
            return &kNotePorts;
        if (!std::strcmp(id, CLAP_EXT_TIMER_SUPPORT))
            return &kTimerSupport;
        return nullptr;
    };
    p.on_main_thread = [](const clap_plugin_t *) {};
}

const clap_plugin_factory_t kFactory{[](const clap_plugin_factory_t *) -> uint32_t { return 1; },
                                     [](const clap_plugin_factory_t *, uint32_t) { return &kDesc; },
                                     [](const clap_plugin_factory_t *, const clap_host_t *host,
                                        const char *) -> const clap_plugin_t * {
                                         auto *f = current();
                                         if (!f)
                                             return nullptr;
                                         bind(*f, host);
                                         return &f->plugin;
                                     }};

bool create(PluginInstance &inst, Fake &f, std::string &err)
{
    current() = &f;
    bool ok = inst.create(&kFactory, &kDesc, err);
    current() = nullptr;
    return ok;
}

bool activate(PluginInstance &inst, uint32_t maxFrames = 64)
{
    AudioConfig c;
    c.sampleRate = 48000;
    c.maxFrames = maxFrames;
    std::string err;
    return inst.activate(c, err);
}

struct Block
{
    std::vector<float> left, right;
    float *outs[2]{};
    AudioBlock block;

    explicit Block(uint32_t frames) : left(frames), right(frames)
    {
        outs[0] = left.data();
        outs[1] = right.data();
        block.outputs = outs;
        block.outputChannels = 2;
        block.frames = frames;
    }
};

MidiEvent noteOn(uint32_t frame, uint8_t key = 60)
{
    uint8_t bytes[3] = {0x90, key, 100};
    MidiEvent m;
    makeMidiEvent(bytes, 3, frame, m);
    return m;
}

// stop_processing belongs to the audio thread, which is the test's own here
void stopAndDestroy(PluginInstance &inst)
{
    inst.requestStopProcessing();
    Block b(64);
    inst.process(b.block);
    inst.destroy();
}
} // namespace

TEST_CASE("a plugin whose init fails leaves no timer behind")
{
    CountingLoop loop;
    Fake fake;
    fake.timerInInit = true;
    fake.initOk = false;
    {
        PluginInstance inst(loop);
        std::string err;
        REQUIRE_FALSE(create(inst, fake, err));
        REQUIRE(err.find("init failed") != std::string::npos);
        REQUIRE(fake.timer != CLAP_INVALID_ID);
        REQUIRE(fake.destroys == 1);
        REQUIRE(loop.timers.empty());
    }
    REQUIRE(loop.timers.empty());
}

TEST_CASE("a plugin may unregister its timer while it is destroyed")
{
    CountingLoop loop;
    Fake fake;
    fake.timerInInit = true;
    fake.unregisterInDestroy = true;
    PluginInstance inst(loop);
    std::string err;
    REQUIRE(create(inst, fake, err));
    REQUIRE(loop.timers.size() == 1);
    inst.destroy();
    REQUIRE(fake.unregisterResult);
    REQUIRE(loop.timers.empty());
}

TEST_CASE("timers a plugin leaves registered are removed when it is destroyed")
{
    CountingLoop loop;
    Fake fake;
    fake.timerInInit = true;
    PluginInstance inst(loop);
    std::string err;
    REQUIRE(create(inst, fake, err));
    inst.destroy();
    REQUIRE(fake.destroys == 1);
    REQUIRE(loop.timers.empty());
}

TEST_CASE("an extension with a null function is treated as absent")
{
    CountingLoop loop;
    Fake fake;
    fake.nullParamsFunction = true;
    PluginInstance inst(loop);
    std::string err;
    REQUIRE(create(inst, fake, err));
    REQUIRE(inst.params() == nullptr);
    REQUIRE(inst.audioPorts() != nullptr);
    REQUIRE(inst.notePorts() != nullptr);
}

TEST_CASE("a plugin with a null clap_plugin function is refused")
{
    CountingLoop loop;
    Fake fake;
    PluginInstance inst(loop);
    current() = &fake;
    const clap_plugin_factory_t broken{
        kFactory.get_plugin_count, kFactory.get_plugin_descriptor,
        [](const clap_plugin_factory_t *f, const clap_host_t *host, const char *id) {
            auto *p = kFactory.create_plugin(f, host, id);
            const_cast<clap_plugin_t *>(p)->on_main_thread = nullptr;
            return p;
        }};
    std::string err;
    REQUIRE_FALSE(inst.create(&broken, &kDesc, err));
    current() = nullptr;
    REQUIRE(err.find("on_main_thread") != std::string::npos);
    REQUIRE(fake.destroys == 1);
    REQUIRE(inst.plugin() == nullptr);
}

TEST_CASE("an audio port with an absurd channel count fails activation")
{
    CountingLoop loop;
    Fake fake;
    fake.outputChannels = 100000;
    PluginInstance inst(loop);
    std::string err;
    REQUIRE(create(inst, fake, err));
    AudioConfig c;
    c.sampleRate = 48000;
    c.maxFrames = 64;
    REQUIRE_FALSE(inst.activate(c, err));
    REQUIRE(err.find("channels") != std::string::npos);
    REQUIRE(fake.activations == 0);
}

TEST_CASE("a large block is split into chunks with midi at the right offsets")
{
    CountingLoop loop;
    Fake fake;
    PluginInstance inst(loop);
    std::string err;
    REQUIRE(create(inst, fake, err));
    REQUIRE(inst.noteDialect() == NoteDialect::Clap);
    REQUIRE(activate(inst, 64));

    MidiEvent midi[3] = {noteOn(10), noteOn(70), noteOn(200)};
    Block b(256);
    b.block.midi = midi;
    b.block.midiCount = 3;
    inst.process(b.block);

    REQUIRE(fake.chunks.size() == 4);
    for (auto &c : fake.chunks)
        REQUIRE(c.frames == 64);
    REQUIRE(fake.chunks[0].noteTimes == std::vector<uint32_t>{10});
    REQUIRE(fake.chunks[1].noteTimes == std::vector<uint32_t>{6});
    REQUIRE(fake.chunks[2].noteTimes.empty());
    REQUIRE(fake.chunks[3].noteTimes == std::vector<uint32_t>{8});
    // the first note port speaks only midi 2, so they went to the second
    REQUIRE(fake.chunks[0].notePorts == std::vector<int16_t>{1});
    stopAndDestroy(inst);
}

TEST_CASE("queued midi with a host time lands at its frame in the block")
{
    CountingLoop loop;
    Fake fake;
    PluginInstance inst(loop);
    std::string err;
    REQUIRE(create(inst, fake, err));
    REQUIRE(activate(inst, 64));

    auto a = noteOn(0, 60), late = noteOn(0, 61), untimed = noteOn(0, 62);
    a.hostTime = 1000 + 200;
    late.hostTime = 1000 + 2000;
    REQUIRE(inst.pushMidi(a));
    REQUIRE(inst.pushMidi(late));
    REQUIRE(inst.pushMidi(untimed));
    Block b(256);
    b.block.midiHostTime = 1000;
    b.block.framesPerHostTick = 0.5;
    inst.process(b.block);

    REQUIRE(fake.chunks.size() == 4);
    REQUIRE(fake.chunks[0].noteTimes == std::vector<uint32_t>{0});
    // frame 100, in the second chunk
    REQUIRE(fake.chunks[1].noteTimes == std::vector<uint32_t>{36});
    // past the end of the block, so its last frame
    REQUIRE(fake.chunks[3].noteTimes == std::vector<uint32_t>{63});
    stopAndDestroy(inst);
}

TEST_CASE("events that do not fit the block's list are counted")
{
    CountingLoop loop;
    Fake fake;
    PluginInstance inst(loop);
    std::string err;
    REQUIRE(create(inst, fake, err));
    REQUIRE(activate(inst, 64));
    std::vector<MidiEvent> midi(InputEventList::kCapacity + 10, noteOn(5));
    Block b(64);
    b.block.midi = midi.data();
    b.block.midiCount = (uint32_t)midi.size();
    inst.process(b.block);
    REQUIRE(inst.droppedEvents() == 10);
    stopAndDestroy(inst);
}

TEST_CASE("params are flushed on the audio thread while processing is stopped")
{
    CountingLoop loop;
    Fake fake;
    PluginInstance inst(loop);
    std::string err;
    REQUIRE(create(inst, fake, err));
    REQUIRE(activate(inst, 64));
    Block b(64);
    inst.process(b.block);
    REQUIRE(fake.starts == 1);

    inst.requestStopProcessing();
    inst.process(b.block);
    REQUIRE(fake.stops == 1);
    REQUIRE(inst.setParamValue(1, 0.25));
    // the main thread leaves flushing to the audio thread while active
    inst.idle();
    REQUIRE(fake.flushes == 0);
    inst.process(b.block);
    REQUIRE(fake.flushes == 1);
    REQUIRE(fake.flushedValues == std::vector<double>{0.25});

    auto *hostParams = static_cast<const clap_host_params_t *>(
        fake.host->get_extension(fake.host, CLAP_EXT_PARAMS));
    hostParams->request_flush(fake.host);
    inst.process(b.block);
    REQUIRE(fake.flushes == 2);
    inst.process(b.block);
    REQUIRE(fake.flushes == 2);
    inst.destroy();
}

TEST_CASE("request_process lets a plugin whose start failed start again")
{
    CountingLoop loop;
    Fake fake;
    fake.startOk = false;
    PluginInstance inst(loop);
    std::string err;
    REQUIRE(create(inst, fake, err));
    REQUIRE(activate(inst, 64));
    Block b(64);
    inst.process(b.block);
    inst.process(b.block);
    REQUIRE(fake.starts == 1);
    REQUIRE(fake.processes == 0);

    // flushes still happen while it is not processing
    REQUIRE(inst.setParamValue(1, 0.5));
    inst.process(b.block);
    REQUIRE(fake.flushes == 1);

    fake.startOk = true;
    fake.host->request_process(fake.host);
    inst.process(b.block);
    REQUIRE(fake.starts == 2);
    REQUIRE(fake.processes == 1);
    stopAndDestroy(inst);
}

namespace
{
template <typename Done> bool pumpUntil(PollMainLoop &loop, Done &&done)
{
    auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!done()) {
        if (std::chrono::steady_clock::now() > until)
            return false;
        loop.iterate(1);
    }
    return true;
}
} // namespace

TEST_CASE("a session runs a plugin on a real audio thread through suspend, restart and shutdown")
{
    PollMainLoop loop;
    Fake fake;
    {
        Session session(loop);
        std::string err;
        current() = &fake;
        REQUIRE(session.load(&kFactory, &kDesc, err));
        current() = nullptr;
        AudioRequest request;
        request.sampleRate = 48000;
        request.blockSize = 64;
        REQUIRE(session.startAudio(makeNullAudioBackend(), request, err));
        REQUIRE(session.audioStartFailure() == AudioStartFailure::None);
        REQUIRE(pumpUntil(loop, [&] { return fake.processes.load() > 5; }));

        auto &inst = session.plugin();
        inst.suspendDevice();
        REQUIRE(inst.processingStopped());
        REQUIRE(fake.stops == 1);
        int during = fake.processes;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        REQUIRE(fake.processes == during);

        inst.resumeDevice();
        REQUIRE(pumpUntil(loop, [&] { return fake.processes.load() > during + 5; }));
        REQUIRE(fake.starts == 2);

        fake.host->request_restart(fake.host);
        REQUIRE(pumpUntil(loop, [&] { return fake.activations.load() == 2; }));
        int restarted = fake.processes;
        REQUIRE(pumpUntil(loop, [&] { return fake.processes.load() > restarted + 5; }));

        session.shutdown();
        REQUIRE(session.processedFrames() > 0);
    }
    REQUIRE(fake.destroys == 1);
    REQUIRE(fake.activations == 2);
    REQUIRE(fake.deactivations == 2);
    REQUIRE(fake.starts == fake.stops);
}

TEST_CASE("a session says whether the plugin or the backend failed to start")
{
    PollMainLoop loop;
    Fake fake;
    fake.activateOk = false;
    Session session(loop);
    std::string err;
    current() = &fake;
    REQUIRE(session.load(&kFactory, &kDesc, err));
    current() = nullptr;
    AudioRequest request;
    REQUIRE_FALSE(session.startAudio(makeNullAudioBackend(), request, err));
    REQUIRE(session.audioStartFailure() == AudioStartFailure::Plugin);

    request.blockSize = 0;
    fake.activateOk = true;
    REQUIRE_FALSE(session.startAudio(makeNullAudioBackend(), request, err));
    REQUIRE(session.audioStartFailure() == AudioStartFailure::Backend);
}

namespace
{
// renders on its own thread; told to, it grows its blocks as a jack server can
struct ResizingBackend : AudioBackend
{
    std::atomic<uint32_t> frames{64};
    std::atomic<bool> resized{false};
    std::atomic<bool> running{false};
    std::thread thread;

    ~ResizingBackend() override { stop(); }

    bool open(const AudioRequest &, AudioConfig &actual, std::string &) override
    {
        actual.sampleRate = 48000;
        actual.maxFrames = frames;
        return true;
    }
    bool start(Render render, std::string &) override
    {
        running = true;
        thread = std::thread([this, render] {
            std::vector<float> left, right;
            while (running) {
                uint32_t n = frames;
                left.assign(n, 0.f);
                right.assign(n, 0.f);
                float *outs[2] = {left.data(), right.data()};
                AudioBlock b;
                b.outputs = outs;
                b.outputChannels = 2;
                b.frames = n;
                render(b);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        return true;
    }
    void stop() override
    {
        running = false;
        if (thread.joinable())
            thread.join();
    }
    void close() override { stop(); }
    const char *name() const override { return "resizing"; }
    bool configChanged(AudioConfig &actual) override
    {
        if (!resized.exchange(false))
            return false;
        actual.sampleRate = 48000;
        actual.maxFrames = frames;
        return true;
    }

    // blocks grow at once; the host hears of it on its next poll
    void grow(uint32_t to)
    {
        frames = to;
        resized = true;
    }
};
} // namespace

TEST_CASE("a session reactivates the plugin on the main thread when the block size grows")
{
    PollMainLoop loop;
    Fake fake;
    {
        Session session(loop);
        std::string err;
        current() = &fake;
        REQUIRE(session.load(&kFactory, &kDesc, err));
        current() = nullptr;
        auto backend = std::make_unique<ResizingBackend>();
        auto *audio = backend.get();
        REQUIRE(session.startAudio(std::move(backend), AudioRequest{}, err));
        REQUIRE(fake.activatedMaxFrames == 64);
        REQUIRE(pumpUntil(loop, [&] { return fake.processes.load() > 5; }));

        audio->grow(256);
        REQUIRE(pumpUntil(loop, [&] { return fake.activations.load() == 2; }));
        CHECK(fake.deactivations == 1);
        CHECK(fake.activatedMaxFrames == 256);
        CHECK(session.audioConfig().maxFrames == 256);
        // the old activation never saw a block past its max
        CHECK(fake.largestBeforeActivate == 64);
        // processing goes on at the new size
        REQUIRE(pumpUntil(loop, [&] { return fake.largestChunk.load() == 256; }));
        CHECK(fake.stops == 1);
        CHECK(fake.starts == 2);
        session.shutdown();
    }
    CHECK_FALSE(fake.lifecycleOffMain);
    CHECK(fake.activations == 2);
    CHECK(fake.deactivations == 2);
    CHECK(fake.starts == fake.stops);
}

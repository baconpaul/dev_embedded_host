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

#include "validate.h"

#include "report.h"

#include "core/plugin_instance.h"
#include "core/plugin_library.h"
#include "core/poll_main_loop.h"

#include <condition_variable>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace deh
{

namespace
{
using embedded::Diagnostics;
using embedded::EmbeddedHost;
using embedded::Thread;

constexpr uint32_t kBlock = 256;

class Checks
{
  public:
    explicit Checks(FILE *out) : out_(out) {}

    void pass(const std::string &name, const std::string &detail) { line("PASS", name, detail); }
    void warn(const std::string &name, const std::string &detail)
    {
        ++warns_;
        line("WARN", name, detail);
    }
    void fail(const std::string &name, const std::string &detail)
    {
        ++fails_;
        line("FAIL", name, detail);
    }
    // fails with the first matching problem when count is not zero
    void expectNone(const std::string &name, uint32_t count, const Diagnostics &d,
                    const char *needle, const std::string &ok, bool warnOnly = false)
    {
        if (!count) {
            pass(name, ok);
            return;
        }
        std::string detail = std::to_string(count) + (count == 1 ? " time" : " times");
        for (auto &p : d.problems)
            if (!needle || p.find(needle) != std::string::npos) {
                detail += ", e.g. " + p;
                break;
            }
        warnOnly ? warn(name, detail) : fail(name, detail);
    }

    int finish()
    {
        std::fprintf(out_, "validate: %u pass, %u warn, %u fail\n", passes_, warns_, fails_);
        return fails_ ? 1 : 0;
    }

  private:
    void line(const char *level, const std::string &name, const std::string &detail)
    {
        if (level[0] == 'P')
            ++passes_;
        std::fprintf(out_, "%s  %s: %s\n", level, name.c_str(), detail.c_str());
    }

    FILE *out_;
    uint32_t passes_{0}, warns_{0}, fails_{0};
};

// process() on one thread of its own, as a host's audio callback would
class AudioDriver
{
  public:
    explicit AudioDriver(PluginInstance &inst)
        : inst_(inst), left_(kBlock), right_(kBlock), worker_([this] { work(); })
    {}
    ~AudioDriver()
    {
        {
            std::lock_guard<std::mutex> g(m_);
            quit_ = true;
        }
        cv_.notify_all();
        worker_.join();
    }
    AudioDriver(const AudioDriver &) = delete;
    AudioDriver &operator=(const AudioDriver &) = delete;

    // returns when the worker has processed them
    void run(int blocks)
    {
        std::unique_lock<std::mutex> l(m_);
        pending_ = blocks;
        cv_.notify_all();
        cv_.wait(l, [this] { return pending_ == 0; });
    }

  private:
    void work()
    {
        float *outs[2] = {left_.data(), right_.data()};
        AudioBlock b;
        b.outputs = outs;
        b.outputChannels = 2;
        b.frames = kBlock;
        std::unique_lock<std::mutex> l(m_);
        for (;;) {
            cv_.wait(l, [this] { return quit_ || pending_ > 0; });
            if (quit_)
                return;
            int blocks = pending_;
            l.unlock();
            for (int i = 0; i < blocks; ++i)
                inst_.process(b);
            l.lock();
            pending_ = 0;
            cv_.notify_all();
        }
    }

    PluginInstance &inst_;
    std::vector<float> left_, right_;
    std::mutex m_;
    std::condition_variable cv_;
    int pending_{0};
    bool quit_{false};
    std::thread worker_;
};

bool hasFeature(const clap_plugin_descriptor_t *d, const char *feature)
{
    for (auto f = d->features; f && *f; ++f)
        if (!std::strcmp(*f, feature))
            return true;
    return false;
}

std::string plural(uint32_t n, const char *what)
{
    return std::to_string(n) + " " + what + (n == 1 ? "" : "s");
}

uint32_t problemCount(const Diagnostics &d)
{
    return d.incompleteExtension + d.routingBadFlags + d.outputsBeforeDelivery + d.invalidOutputs +
           d.pixelsSizeMismatch + d.unknownElements + d.unroutedOutputs + d.refusedOutputs +
           d.setPixelsRejected + d.setPixelsBeforeDelivery + d.badFrameRequests +
           d.badPreferredApi + d.badQueries + d.badRenderResult + d.badDamage + d.guardViolations +
           d.offMainThread + d.reentrantCalls + d.requestsBeforeDelivery + d.eventsBeforeOptIn +
           d.routingBeforeOptIn + d.hostLimits;
}

// the plugin's lights lit and motors running, which suspend should have stopped
uint32_t outputsLit(EmbeddedHost &host, const embedded::Device &device)
{
    uint32_t lit = 0;
    std::vector<clap_color_t> px;
    for (auto &e : device.elements) {
        if (!host.pluginOwns(e.id))
            continue;
        if (host.shownPixels(e.id, px))
            for (auto &c : px)
                lit += c.alpha != 0;
        lit += host.rumbleIntensity(e.id) > 0;
    }
    return lit;
}
} // namespace

int runValidation(const std::string &path, const std::string &pluginId,
                  const embedded::Device &device, FILE *out)
{
    std::string err;
    auto library = PluginLibrary::open(path, err);
    if (!library) {
        std::fprintf(stderr, "dev_embedded_host: %s\n", err.c_str());
        return 1;
    }
    auto *desc = library->find(pluginId);
    if (!desc) {
        std::fprintf(stderr, "dev_embedded_host: no plugin %s in %s\n", pluginId.c_str(),
                     path.c_str());
        return 1;
    }
    return runValidation(library->factory(), desc, device, out);
}

int runValidation(const clap_plugin_factory_t *factory, const clap_plugin_descriptor_t *desc,
                  const embedded::Device &device, FILE *out)
{
    PollMainLoop loop;
    std::string err;
    auto inst = std::make_unique<PluginInstance>(loop, device);
    auto &host = inst->embedded();
    host.setLogProblems(false);
    Checks c(out);
    if (!inst->create(factory, desc, err)) {
        std::fprintf(out, "validate: %s\n", desc->id);
        c.fail("create", err);
        return c.finish();
    }
    printPluginReport(*inst, out);
    std::fprintf(out, "\nvalidate: %s (%s) on %s %s\n", desc->name, desc->id, device.info.vendor,
                 device.info.product);

    bool ext = inst->extension(CLAP_EXT_EMBEDDED_HARDWARE) != nullptr;
    bool feature = hasFeature(desc, CLAP_PLUGIN_FEATURE_EMBEDDED_HARDWARE);
    bool optedInInit = host.optedIn();
    AudioDriver audio(*inst);

    auto finishWith = [&](bool checkDestroy) {
        if (inst->active()) {
            inst->requestStopProcessing();
            audio.run(1);
        }
        std::vector<clap_id> open;
        for (auto id : host.displayIds()) {
            EmbeddedHost::DisplayView v;
            if (host.display(id, v) && v.claimed)
                open.push_back(id);
        }
        uint32_t problemsBefore = problemCount(host.diagnostics());
        inst->deactivate();
        inst->destroy();
        if (!checkDestroy)
            return c.finish();
        auto after = host.diagnostics();
        uint32_t stillOpen = 0, stillOwned = 0;
        for (auto id : open) {
            EmbeddedHost::DisplayView v;
            stillOpen += host.display(id, v) && v.claimed;
        }
        for (auto &e : device.elements)
            stillOwned += host.pluginOwns(e.id);
        uint32_t problems = problemCount(after) - problemsBefore;
        if (stillOpen || stillOwned)
            c.fail("destroy", plural(stillOpen, "display") + " still open and " +
                                  plural(stillOwned, "output") + " still the plugin's");
        else if (problems)
            c.fail("destroy",
                   plural(problems, "problem") + " during destroy, the last " +
                       (after.problems.empty() ? std::string("unknown") : after.problems.back()));
        else
            c.pass("destroy", plural((uint32_t)open.size(), "display") +
                                  " closed and every output taken back, without a problem");
        return c.finish();
    };

    AudioConfig config;
    config.sampleRate = 48000;
    config.maxFrames = kBlock;
    if (!inst->activate(config, err)) {
        c.fail("activate", err);
        return finishWith(false);
    }
    // a plugin may ask for the space later than init
    audio.run(2);
    inst->idle();
    audio.run(2);
    inst->idle();

    if (!ext && !host.optedIn()) {
        if (feature)
            c.warn("descriptor feature", "lists embedded-hardware but offers no " +
                                             std::string(CLAP_EXT_EMBEDDED_HARDWARE));
        host.press(embedded::ids::kFaceSouth, true);
        audio.run(2);
        inst->idle();
        host.press(embedded::ids::kFaceSouth, false);
        audio.run(2);
        inst->idle();
        if (host.eventsSent(Thread::Process) || host.resetsSent(Thread::Process) ||
            host.eventsSent(Thread::Main) || host.resetsSent(Thread::Main))
            c.fail("no opt in", "the host sent events to a plugin which never asked for them");
        else
            c.pass("no opt in",
                   "no extension and the event space never asked for: a plain CLAP, which the "
                   "host leaves alone");
        return finishWith(false);
    }

    if (ext && !feature)
        c.warn("descriptor feature",
               "offers the extension but not the embedded-hardware feature, so a launcher will "
               "not list it first");
    else if (!ext)
        c.pass("descriptor feature", "no plugin side, nothing to mark");
    else
        c.pass("descriptor feature", "embedded-hardware");

    auto d = host.diagnostics();
    if (ext)
        c.expectNone("plugin side", d.incompleteExtension, d, "is null",
                     "every function of clap_plugin_embedded_hardware is set");

    if (!host.optedIn()) {
        c.fail("opt in", "offers the plugin side but never asked the event registry for the space, "
                         "so it gets no events");
        return finishWith(false);
    }
    c.pass("opt in", optedInInit ? "asked the event registry for the space in init()"
                                 : "asked the event registry for the space after init()");

    d = host.diagnostics();
    if (d.eventsBeforeOptIn || d.routingBeforeOptIn)
        c.fail("host gating", "the host sent events or asked routing before the opt in");
    else
        c.pass("host gating", "no event and no routing call before the opt in and init()");

    uint32_t asked = 0, toProcess = 0, toMain = 0, dropped = 0;
    for (auto &e : device.elements)
        for (auto t : embedded::inputEventTypes(e)) {
            ++asked;
            auto r = host.inputRouting(e.id, t);
            toProcess += (r & CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS) != 0;
            toMain += (r & CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD) != 0;
            dropped += r == 0;
        }
    uint32_t outputs = 0, taken = 0;
    for (auto &e : device.elements)
        for (auto t : embedded::outputEventTypes(e)) {
            ++outputs;
            taken += host.outputRouting(e.id, t) != 0;
        }
    std::string routes = std::to_string(asked) + " inputs x types: " + std::to_string(toProcess) +
                         " to process(), " + std::to_string(toMain) + " to the main thread, " +
                         std::to_string(dropped) + " dropped; " + std::to_string(taken) + " of " +
                         std::to_string(outputs) + " outputs taken";
    c.expectNone("routing", d.routingBadFlags, d, "route bits", routes);
    if (!ext)
        c.pass("plugin side", "not offered: the header's defaults apply, BUTTON, SWITCH, VALUE, "
                              "DELTA and TOUCH to process(), every output from both threads");
    else if (toProcess + toMain == 0)
        c.warn("routing", "every input routed 0: the plugin hears nothing");

    const std::string pixelsApi = CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS;
    for (auto id : host.displayIds()) {
        EmbeddedHost::DisplayView v;
        if (!host.display(id, v) || !v.offered)
            continue;
        std::string name = "display " + std::to_string(id);
        if (d.badPreferredApi)
            c.fail(name + " preferred api", "returned true with no api");
        else if (!v.preferredApi.empty() && v.preferredApi != pixelsApi)
            c.warn(name + " preferred api", "prefers " + v.preferredApi +
                                                ", which this host does not offer; it got " +
                                                pixelsApi);
        else
            c.pass(name + " preferred api",
                   v.preferredApi.empty() ? "no preference" : v.preferredApi);
        if (v.claimed)
            c.pass(name + " open", "claimed with " + pixelsApi + " at " + std::to_string(v.width) +
                                       "x" + std::to_string(v.height));
        else
            c.warn(name + " open", "declined " + pixelsApi +
                                       ", which every host offers; the host keeps the screen");
    }
    uint32_t rendersBefore = host.diagnostics().renders;
    host.tick();
    d = host.diagnostics();
    bool claimed = false;
    for (auto id : host.displayIds()) {
        EmbeddedHost::DisplayView v;
        claimed |= host.display(id, v) && v.claimed;
    }
    if (claimed) {
        if (d.renders == rendersBefore)
            c.fail("display render", "no display_render after display_set_visible(true)");
        else if (d.rendersKept || d.rendersUnchanged)
            c.warn("display render", "the first render did not return RENDERED, so nothing is "
                                     "shown");
        else
            c.expectNone("display render", d.guardViolations, d, "display_render(",
                         "rendered after set_visible(true), nothing written outside the buffer");
    }

    audio.run(2);
    inst->idle();
    if (host.resetsSent(Thread::Process) < 1)
        c.fail("reset on process", "no RESET reached process() when delivery started");
    else
        c.pass("reset on process", "RESET for every panel at the first process()");
    // RESET goes to a thread which gets any event of the panel
    bool mainGetsInputs = host.hasPluginSide() && toMain;
    if (mainGetsInputs) {
        if (host.resetsSent(Thread::Main) < 1)
            c.fail("reset on main", "no RESET reached process_main_thread()");
        else
            c.pass("reset on main", "RESET when input_routing was first asked");
    }

    uint32_t sticks = 0;
    for (auto &e : device.elements) {
        switch (e.kind) {
        case CLAP_EMBEDDED_HARDWARE_KIND_BUTTON:
            if (e.role == CLAP_EMBEDDED_HARDWARE_INPUT_MENU)
                continue;
            host.press(e.id, true);
            audio.run(2);
            inst->idle();
            host.tick();
            host.press(e.id, false);
            audio.run(2);
            inst->idle();
            host.tick();
            break;
        case CLAP_EMBEDDED_HARDWARE_KIND_ENCODER:
            for (int steps : {1, 3, -2, -2}) {
                host.encoderDelta(e.id, steps);
                audio.run(1);
                inst->idle();
            }
            host.tick();
            break;
        case CLAP_EMBEDDED_HARDWARE_KIND_STICK:
            ++sticks;
            host.setAxes(e.id, 0.5, -0.5);
            audio.run(1);
            inst->idle();
            host.setAxes(e.id, 0, 0);
            audio.run(1);
            inst->idle();
            break;
        default:
            break;
        }
    }
    // the host menu takes the main panel's inputs and focus, then gives them back
    host.press(embedded::ids::kFaceSouth, true);
    host.menuOpen(true);
    host.press(embedded::ids::kFaceEast, true);
    audio.run(2);
    inst->idle();
    host.press(embedded::ids::kFaceEast, false);
    host.menuOpen(false);
    audio.run(2);
    inst->idle();
    host.press(embedded::ids::kFaceSouth, false);
    audio.run(2);
    inst->idle();
    host.tick();

    std::string delivered = std::to_string(host.eventsSent(Thread::Process)) +
                            " events to process(), " +
                            std::to_string(host.eventsSent(Thread::Main)) +
                            " to process_main_thread(), with the menu's RESET and FOCUS";
    if ((toProcess && !host.eventsSent(Thread::Process)) ||
        (toMain && host.hasPluginSide() && !host.eventsSent(Thread::Main)))
        c.fail("scripted inputs", "routed inputs did not arrive: " + delivered);
    else
        c.pass("scripted inputs", delivered + (sticks ? "" : "; the device has no stick"));
    if (inst->processErrors())
        c.fail("process",
               plural(inst->processErrors(), "process call") + " returned CLAP_PROCESS_ERROR");
    else
        c.pass("process", "no CLAP_PROCESS_ERROR");

    // left alone, the plugin should stop asking for the main thread
    uint32_t callsBefore = host.diagnostics().mainThreadCalls;
    for (int i = 0; i < 8; ++i) {
        audio.run(1);
        inst->idle();
    }
    uint32_t idleCalls = host.diagnostics().mainThreadCalls - callsBefore;
    if (host.hasPluginSide()) {
        if (idleCalls >= 8)
            c.warn("process_main_thread", "asked for on every pass with no input: it never rests");
        else
            c.pass("process_main_thread", plural(idleCalls, "call") + " in 8 idle passes");
    }

    uint32_t rendersAwake = host.diagnostics().renders;
    inst->suspendDevice([&] { audio.run(1); });
    uint32_t litAsleep = 0, shownAsleep = 0;
    for (int i = 0; i < 4; ++i) {
        audio.run(1);
        inst->idle();
        host.tick();
        litAsleep += outputsLit(host, device);
        for (auto id : host.displayIds()) {
            EmbeddedHost::DisplayView v;
            shownAsleep += host.display(id, v) && v.visible;
        }
    }
    uint32_t rendersAsleep = host.diagnostics().renders - rendersAwake;
    uint32_t mainResets = host.resetsSent(Thread::Main);
    uint32_t audioResets = host.resetsSent(Thread::Process);
    inst->resumeDevice();
    audio.run(2);
    inst->idle();
    host.tick();
    d = host.diagnostics();
    if (rendersAsleep)
        c.fail("suspend", "the host rendered while suspended");
    else if (litAsleep)
        c.fail("suspend", "the plugin's lights or rumble stayed on while suspended");
    else if (shownAsleep)
        c.fail("suspend", "a display stayed visible while suspended");
    else if (host.resetsSent(Thread::Process) <= audioResets ||
             (mainGetsInputs && host.resetsSent(Thread::Main) <= mainResets))
        c.fail("resume", "no RESET after resume");
    else if (claimed && d.renders <= rendersAwake)
        c.fail("resume", "no render after the display was shown again");
    else
        c.pass("suspend/resume", "lights off and displays hidden while asleep, RESET on each "
                                 "thread and a render after resume");

    d = host.diagnostics();
    c.expectNone("outputs before delivery", d.outputsBeforeDelivery + d.setPixelsBeforeDelivery, d,
                 "before output_routing", "none", true);
    c.expectNone("output events", d.invalidOutputs, d, nullptr,
                 std::to_string(d.acceptedOutputs) + " accepted, " +
                     std::to_string(d.ignoredOutputs) + " legal but without effect");
    c.expectNone("PIXELS size", d.pixelsSizeMismatch, d, "has header.size",
                 "every header.size matches");
    c.expectNone("element ids", d.unknownElements, d, "unknown element", "all known");
    c.expectNone("output threads", d.unroutedOutputs, d, "not this thread",
                 "every output came from a thread output_routing named");
    c.expectNone("set_pixels", d.setPixelsRejected, d, "set_pixels",
                 "only for elements routed to the main thread");
    c.expectNone("output queue", d.refusedOutputs, d, "refused", "nothing refused");
    c.expectNone("frame requests", d.badFrameRequests, d, "display_request_frame",
                 "only for open displays", true);
    if (claimed) {
        uint32_t rendered = d.renders - d.rendersKept - d.rendersUnchanged;
        c.expectNone("render results", d.badRenderResult, d, "not a render result",
                     plural(d.renders, "render") + ": " + std::to_string(rendered) + " RENDERED (" +
                         std::to_string(d.rendersDamaged) + " with damage), " +
                         std::to_string(d.rendersUnchanged) + " UNCHANGED, " +
                         std::to_string(d.rendersKept) + " FAILED");
        c.expectNone("damage", d.badDamage, d, "damage", "every rect inside the canvas");
    }
    c.expectNone("queries", d.badQueries, d, "capacity",
                 "get_element_detail and get_input_state given room for their structs");
    c.expectNone("threads", d.offMainThread, d, "[main-thread]",
                 "every [main-thread] host call came from the main thread");
    c.expectNone("re-entrancy", d.reentrantCalls, d, "inside",
                 "the host never called the plugin from inside one of its calls");

    return finishWith(true);
}

} // namespace deh

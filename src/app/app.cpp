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

#include "app.h"

#include "clap_gui_view.h"
#include "handheld_view.h"
#include "options.h"
#include "params_view.h"
#include "preset_browser_view.h"
#include "remote_controls_view.h"
#include "report.h"
#include "validate.h"

#include "core/poll_main_loop.h"
#include "core/session.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace deh
{

namespace
{
volatile std::sig_atomic_t gInterrupted = 0;

void onSignal(int)
{
    gInterrupted = 1;
}

// the plugin's request_quit ends the run, as a launcher would take it back
class QuitListener : public embedded::EmbeddedHost::Listener
{
  public:
    explicit QuitListener(std::function<void()> fn) : fn_(std::move(fn)) {}
    void quitRequested(const std::string &reason) override
    {
        std::printf("plugin asked to quit%s%s\n", reason.empty() ? "" : ": ", reason.c_str());
        fn_();
    }

  private:
    std::function<void()> fn_;
};

embedded::Device deviceFor(const Options &o)
{
    auto d = embedded::makeHandheld(o.screenWidth, o.screenHeight,
                                    o.verticalHandheld ? embedded::HandheldForm::Vertical
                                                       : embedded::HandheldForm::Landscape);
    if (!o.housingColor.empty())
        d.housingColor = o.housingColor;
    return d;
}

int runPrint(const Options &o)
{
    PollMainLoop loop;
    Session session(loop, deviceFor(o));
    std::string err;
    if (!session.load(o.pluginPath, o.pluginId, err)) {
        std::fprintf(stderr, "dev_embedded_host: %s\n", err.c_str());
        return 1;
    }
    printPluginReport(session.plugin(), stdout);
    session.shutdown();
    return 0;
}

int runList(const Options &o)
{
    std::string err;
    auto lib = PluginLibrary::open(o.pluginPath, err);
    if (!lib) {
        std::fprintf(stderr, "dev_embedded_host: %s\n", err.c_str());
        return 1;
    }
    printPluginList(*lib, stdout);
    return 0;
}

int runPrintPresets(const Options &o)
{
    std::string err;
    auto lib = PluginLibrary::open(o.pluginPath, err);
    if (!lib) {
        std::fprintf(stderr, "dev_embedded_host: %s\n", err.c_str());
        return 1;
    }
    auto *desc = lib->find(o.pluginId);
    if (!desc) {
        std::fprintf(stderr, "dev_embedded_host: no plugin%s%s in %s\n",
                     o.pluginId.empty() ? "" : " ", o.pluginId.c_str(), o.pluginPath.c_str());
        return 1;
    }
    auto *factory = presets::discoveryFactory(lib->entry());
    if (!factory) {
        std::printf("presets: %s has no preset discovery factory\n", desc->id);
        return 0;
    }
    auto start = std::chrono::steady_clock::now();
    auto index = presets::scan(factory, desc->id, desc->version ? desc->version : "");
    double seconds =
        std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    printPresetReport(index, seconds, stdout);
    return 0;
}

void printMidiSources(const char *backend, const std::vector<std::string> &sources,
                      const std::vector<std::string> &opened)
{
    std::printf("midi inputs (%s): %zu\n", backend, sources.size());
    for (size_t i = 0; i < sources.size(); ++i) {
        bool open = std::find(opened.begin(), opened.end(), sources[i]) != opened.end();
        std::printf("  %zu: %s%s\n", i, sources[i].c_str(), open ? "  [open]" : "");
    }
}

void startMidi(Session &session, const Options &o, const NativeServices &services)
{
    auto selection = MidiSelection::parse(o.midiIn);
    if (auto *audio = session.audioBackend(); audio && audio->deliversMidi()) {
        auto &cfg = session.audioConfig();
        printMidiSources(audio->name(), cfg.midiSources, cfg.midiOpened);
        if (selection.mode != MidiSelection::Mode::None && cfg.midiOpened.empty())
            std::printf("midi: no matching input for '%s'\n",
                        o.midiIn.empty() ? "all" : o.midiIn.c_str());
        return;
    }
    if (!services.makeMidi) {
        std::printf("midi: no midi input on this platform\n");
        return;
    }
    auto midi = services.makeMidi();
    if (!midi) {
        std::printf("midi: could not create the midi input\n");
        return;
    }
    auto sources = midi->sources();
    std::printf("midi inputs (%s): %zu\n", midi->name(), sources.size());
    for (size_t i = 0; i < sources.size(); ++i)
        std::printf("  %zu: %s%s\n", i, sources[i].c_str(),
                    selection.matches(i, sources[i]) ? "  [open]" : "");
    if (selection.mode == MidiSelection::Mode::None)
        return;
    std::vector<std::string> opened;
    std::string err;
    if (!session.startMidi(std::move(midi), selection, opened, err))
        std::printf("midi: %s\n", err.c_str());
    else if (opened.empty())
        std::printf("midi: no matching input for '%s'\n",
                    o.midiIn.empty() ? "all" : o.midiIn.c_str());
}

bool startAudio(Session &session, const Options &o, const NativeServices &services)
{
    AudioRequest request;
    request.sampleRate = o.sampleRate;
    request.blockSize = o.blockSize;
    request.midi = MidiSelection::parse(o.midiIn);
    std::string err;

    if (o.audio == Options::Audio::Native) {
        auto backend = services.makeAudio ? services.makeAudio() : nullptr;
        if (!backend) {
            std::fprintf(stderr, "[host] no native audio on this platform, using null\n");
        } else if (session.startAudio(std::move(backend), request, err)) {
            return true;
        } else if (session.audioStartFailure() == AudioStartFailure::Plugin) {
            // the null backend would activate the plugin the same way
            std::fprintf(stderr, "dev_embedded_host: audio: %s\n", err.c_str());
            return false;
        } else {
            std::fprintf(stderr, "[host] native audio failed (%s), using null\n", err.c_str());
        }
    }
    if (!session.startAudio(makeNullAudioBackend(), request, err)) {
        std::fprintf(stderr, "dev_embedded_host: audio: %s\n", err.c_str());
        return false;
    }
    return true;
}

int runViews(const Options &o, const NativeServices &services)
{
    if (!services.makePlatform) {
        std::fprintf(stderr, "dev_embedded_host: no windowing on this platform yet\n");
        return 1;
    }
    auto platform = services.makePlatform();
    if (!platform) {
        std::fprintf(stderr, "dev_embedded_host: could not start the windowing platform\n");
        return 1;
    }
    auto &loop = platform->loop();
    Session session(loop, deviceFor(o));
    std::string err;
    if (!session.load(o.pluginPath, o.pluginId, err)) {
        std::fprintf(stderr, "dev_embedded_host: %s\n", err.c_str());
        return 1;
    }
    auto *desc = session.plugin().descriptor();
    std::printf("plugin: %s (%s)\n", desc->name, desc->id);

    if (!startAudio(session, o, services))
        return 1;
    auto &cfg = session.audioConfig();
    std::printf("audio: %s, device \"%s\", %g Hz, max block %u\n",
                session.audioBackend() ? session.audioBackend()->name() : "?", cfg.device.c_str(),
                cfg.sampleRate, cfg.maxFrames);
    if (auto note = audioRequestNote(o, cfg.sampleRate, cfg.maxFrames); !note.empty())
        std::printf("audio: %s\n", note.c_str());
    startMidi(session, o, services);
    std::fflush(stdout);

    bool quitting = false;
    std::unique_ptr<ClapGuiView> gui;
    std::unique_ptr<RemoteControlsView> remote;
    std::unique_ptr<HandheldView> handheld;
    std::unique_ptr<PresetBrowserView> presetBrowser;
    std::unique_ptr<ParamsView> paramsView;
    bool guiOpen = false, remoteOpen = false, handheldOpen = false, presetsOpen = false,
         paramsOpen = false;
    auto quit = [&] {
        if (quitting)
            return;
        quitting = true;
        if (gui)
            gui->close();
        loop.quit();
    };
    platform->setQuitHandler(quit);
    QuitListener quitListener(quit);
    session.plugin().embedded().addListener(&quitListener);
    int exitCode = 0;
    session.setAudioLostHandler([&](const std::string &why) {
        std::fprintf(stderr, "dev_embedded_host: audio stopped: %s; quitting\n", why.c_str());
        exitCode = 1;
        quit();
    });
    // a closed view stays allocated until the loop ends; the last one to close quits
    auto viewClosed = [&](bool &open) {
        open = false;
        if (!guiOpen && !remoteOpen && !handheldOpen && !presetsOpen && !paramsOpen)
            quit();
    };
    auto fail = [&](const std::string &why) {
        std::fprintf(stderr, "dev_embedded_host: %s\n", why.c_str());
        gui.reset();
        remote.reset();
        handheld.reset();
        presetBrowser.reset();
        paramsView.reset();
        session.shutdown();
        return 1;
    };

    if (o.clapGui) {
        gui = std::make_unique<ClapGuiView>(*platform, session.plugin(),
                                            [&] { viewClosed(guiOpen); });
        if (!gui->open(err))
            return fail(err);
        guiOpen = true;
        std::printf("gui: %s%s\n", platform->clapWindowApi(),
                    gui->floating() ? " floating" : " embedded");
    }
    if (o.remoteControls) {
        remote = std::make_unique<RemoteControlsView>(*platform, session.plugin(),
                                                      [&] { viewClosed(remoteOpen); });
        if (!remote->open(err))
            return fail(err);
        remoteOpen = true;
        auto m = remote->model();
        std::printf("remote controls: %d pages, showing \"%s\"\n", remote->remotePageCount(),
                    remotePageLabel(m).c_str());
        if (!m.notice.empty())
            std::printf("remote controls: %s\n", m.notice.c_str());
    }
    // nobody looks at the displays without the handheld
    session.plugin().embedded().setShown(o.embeddedGui);
    if (o.embeddedGui) {
        handheld = std::make_unique<HandheldView>(
            *platform, session.plugin(), [&] { viewClosed(handheldOpen); }, quit);
        if (!handheld->open(err))
            return fail(err);
        handheldOpen = true;
        auto &l = handheld->layout();
        std::string zoom = l.screen.w != l.screenPixelWidth
                               ? " at " + std::to_string((int)std::lround(l.zoom * 100)) + "%"
                               : "";
        std::printf("handheld: %dx%d, screen %dx%d%s, %s\n", l.width, l.height, l.screenPixelWidth,
                    l.screenPixelHeight, zoom.c_str(),
                    handheldScreenName(handheld->model().screen));
    }
    if (o.presets) {
        auto *factory = presets::discoveryFactory(session.library()->entry());
        presetBrowser = std::make_unique<PresetBrowserView>(*platform, session.plugin(), factory,
                                                            presets::defaultCacheDir(),
                                                            [&] { viewClosed(presetsOpen); });
        if (!presetBrowser->open(err))
            return fail(err);
        presetsOpen = true;
        if (!presetBrowser->hasFactory())
            std::printf("presets: the plugin has no preset discovery factory\n");
        else if (presetBrowser->hasIndex())
            std::printf("presets: %zu from the cache\n", presetBrowser->index().presets.size());
        else
            std::printf("presets: not scanned yet\n");
    }
    if (o.params) {
        paramsView = std::make_unique<ParamsView>(*platform, session.plugin(),
                                                  [&] { viewClosed(paramsOpen); });
        if (!paramsView->open(err))
            return fail(err);
        paramsOpen = true;
        if (!session.plugin().params())
            std::printf("params: the plugin has no params extension\n");
        else
            std::printf("params: %d in %d modules\n", paramsView->paramCount(),
                        paramsView->moduleCount());
    }
    std::fflush(stdout);

    if (o.runForSeconds > 0)
        loop.addTimer((uint32_t)std::clamp(std::llround(o.runForSeconds * 1000.0), 1LL,
                                           (long long)UINT32_MAX),
                      quit);
    gInterrupted = 0;
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    loop.addTimer(50, [&] {
        if (gInterrupted)
            quit();
    });

    loop.run();

    std::signal(SIGINT, SIG_DFL);
    std::signal(SIGTERM, SIG_DFL);
    gui.reset();
    remote.reset();
    handheld.reset();
    presetBrowser.reset();
    paramsView.reset();
    session.plugin().embedded().removeListener(&quitListener);
    // shutdown destroys the instance
    uint32_t midiMessages = session.plugin().midiReceived();
    session.shutdown();
    double seconds = cfg.sampleRate > 0 ? session.processedFrames() / cfg.sampleRate : 0;
    std::printf("closed cleanly after processing %.2f s of audio and %u midi messages\n", seconds,
                midiMessages);
    return exitCode;
}
} // namespace

int runApp(int argc, char **argv, const NativeServices &services)
{
    std::vector<std::string> args(argv + 1, argv + argc);
    Options o;
    std::string err;
    if (!parseOptions(args, o, err)) {
        std::fprintf(stderr, "dev_embedded_host: %s\n\n%s", err.c_str(), usageText().c_str());
        return 2;
    }
    if (o.help) {
        std::printf("%s", usageText().c_str());
        return 0;
    }
    const char *home = std::getenv("HOME");
#ifdef _WIN32
    if (!home || !*home)
        home = std::getenv("USERPROFILE");
#endif
    o.pluginPath = expandHome(o.pluginPath, home);

    if (!o.list && !o.print && !o.printPresets)
        return runViews(o, services);

    // each mode opens the bundle and closes it again, so entry init never runs twice at once
    int result = 0;
    auto run = [&](bool asked, auto fn) {
        if (!asked)
            return;
        int r = fn(o);
        if (result == 0)
            result = r;
    };
    run(o.list, runList);
    run(o.validate, [](const Options &v) {
        return runValidation(v.pluginPath, v.pluginId, deviceFor(v), stdout);
    });
    // validate prints the report itself
    run(o.print && !o.validate, runPrint);
    run(o.printPresets, runPrintPresets);
    return result;
}

} // namespace deh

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

#include <cstdio>
#include <cstdlib>

#if defined(__APPLE__)
#include "platform/mac/mac_platform.h"
#elif defined(__linux__)
#include "platform/x11/x11_platform.h"
#if DEH_HAVE_JACK
#include "platform/linux/jack_backend.h"
#endif
#elif defined(_WIN32)
#include "platform/win32/win32_platform.h"

#include <ole2.h>
#endif

namespace
{
// ctest's skip code: no display is the machine's limit, not the host's failure
constexpr int kNoDisplay = 77;

[[noreturn]] void noDisplay(const char *why)
{
    std::fprintf(stderr, "dev_embedded_host: %s, so no windows can open\n", why);
    std::exit(kNoDisplay);
}
} // namespace

int main(int argc, char **argv)
{
#if defined(_WIN32)
    // the manifest makes argv and narrow paths utf-8; the console has to be told too
    SetConsoleOutputCP(CP_UTF8);
    // a single threaded apartment with ole, as plugin guis expect of a host's main thread
    OleInitialize(nullptr);
    struct OleScope
    {
        ~OleScope() { OleUninitialize(); }
    } ole;
#endif
    deh::NativeServices services;
#if defined(__APPLE__)
    services.makePlatform = []() -> std::unique_ptr<deh::Platform> {
        if (!deh::macWindowServerAvailable())
            noDisplay("no window server in this session");
        return deh::makeMacPlatform();
    };
    services.makeAudio = deh::makeCoreAudioBackend;
    services.makeMidi = deh::makeCoreMidiInput;
#elif defined(__linux__)
    services.makePlatform = []() -> std::unique_ptr<deh::Platform> {
        auto p = deh::makeX11Platform();
        if (!p)
            noDisplay("no X display");
        return p;
    };
#if DEH_HAVE_JACK
    services.makeAudio = deh::makeJackBackend;
#else
    services.makeAudio = []() -> std::unique_ptr<deh::AudioBackend> {
        std::fprintf(stderr, "[host] built without JACK: its headers were not found at configure "
                             "time\n");
        return nullptr;
    };
#endif
#elif defined(_WIN32)
    services.makePlatform = deh::makeWin32Platform;
    services.makeAudio = deh::makeWasapiBackend;
    services.makeMidi = deh::makeWinMmMidiInput;
#endif
    return deh::runApp(argc, argv, services);
}

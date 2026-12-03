#include "app.h"

#include <cstdio>

#if defined(__APPLE__)
#include "platform/mac/mac_platform.h"
#elif defined(__linux__)
#include "platform/x11/x11_platform.h"
#if DEH_HAVE_JACK
#include "platform/linux/jack_backend.h"
#endif
#endif

int main(int argc, char **argv)
{
    deh::NativeServices services;
#if defined(__APPLE__)
    services.makePlatform = deh::makeMacPlatform;
    services.makeAudio = deh::makeCoreAudioBackend;
    services.makeMidi = deh::makeCoreMidiInput;
#elif defined(__linux__)
    services.makePlatform = deh::makeX11Platform;
#if DEH_HAVE_JACK
    services.makeAudio = deh::makeJackBackend;
#else
    services.makeAudio = []() -> std::unique_ptr<deh::AudioBackend> {
        std::fprintf(stderr, "[host] built without JACK: its headers were not found at configure "
                             "time\n");
        return nullptr;
    };
#endif
#endif
    return deh::runApp(argc, argv, services);
}

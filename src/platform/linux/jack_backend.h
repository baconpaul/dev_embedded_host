#ifndef DEH_PLATFORM_LINUX_JACK_BACKEND_H
#define DEH_PLATFORM_LINUX_JACK_BACKEND_H

#include "core/audio_backend.h"

#include <memory>

namespace deh
{

// one jack client with two audio outs and a midi in, read sample accurately in process
std::unique_ptr<AudioBackend> makeJackBackend();

} // namespace deh

#endif // DEH_PLATFORM_LINUX_JACK_BACKEND_H

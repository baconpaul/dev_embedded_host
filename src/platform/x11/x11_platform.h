#ifndef DEH_PLATFORM_X11_X11_PLATFORM_H
#define DEH_PLATFORM_X11_X11_PLATFORM_H

#include "core/platform.h"

#include <memory>

namespace deh
{

// xlib windows on a poll loop over the x connection; null when there is no display
std::unique_ptr<Platform> makeX11Platform();

} // namespace deh

#endif // DEH_PLATFORM_X11_X11_PLATFORM_H

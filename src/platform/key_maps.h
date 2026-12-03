#ifndef DEH_PLATFORM_KEY_MAPS_H
#define DEH_PLATFORM_KEY_MAPS_H

#include "core/keys.h"

#include <cstdint>

namespace deh
{

// both tables are plain numbers so each builds and is tested on either platform

// an NSEvent keyCode (a kVK_ virtual key, positional on an ansi keyboard)
KeyCode keyFromMacKeyCode(uint16_t keyCode);
// an X11 keysym from XLookupKeysym(event, 0)
KeyCode keyFromX11Keysym(uint32_t keysym);

} // namespace deh

#endif // DEH_PLATFORM_KEY_MAPS_H

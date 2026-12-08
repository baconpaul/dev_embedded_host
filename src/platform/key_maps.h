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

#ifndef DEH_PLATFORM_KEY_MAPS_H
#define DEH_PLATFORM_KEY_MAPS_H

#include "core/keys.h"

#include <cstdint>

namespace deh
{

// the tables are plain numbers so each builds and is tested on any platform

// an NSEvent keyCode (a kVK_ virtual key, positional on an ansi keyboard)
KeyCode keyFromMacKeyCode(uint16_t keyCode);
// an X11 keycode from a server with evdev keycodes, positional like the mac table
KeyCode keyFromX11Keycode(uint32_t keycode);
// an X11 keysym from XLookupKeysym(event, 0), for servers without evdev keycodes
KeyCode keyFromX11Keysym(uint32_t keysym);
// a windows set 1 scan code from a key message's lParam, ored with 0xE000 when its extended
// bit is set; positional like the others
KeyCode keyFromWin32Scancode(uint32_t scancode);

} // namespace deh

#endif // DEH_PLATFORM_KEY_MAPS_H

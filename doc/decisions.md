# Decisions

Choices made for `dev_embedded_host`, a CLAP test host for macOS and Linux which hosts
`clap.gui`, remote controls and the `clap.embedded-hardware/2` draft extension, as merged
into clap's `next` branch (see D14; first written against PR #526's `/1`). Each entry says what was chosen and why. Later changes
append here rather than rewrite.

## Hard constraints

- no sndstation, no clap-helpers, no Qt
- native windowing: Cocoa on macOS, X11 on Linux
- load a `.clap` given on the command line
- `--clapgui` (default), `--embeddedgui`, `--remotecontrols`, combinable, plus `--all`
- a validate mode which prints and checks the plugin against the embedded api
- MIDI in, audio out; audio inputs fed silence
- ships an example plugin; MIT license

## D1. Language, build, layout

- C++20, CMake >= 3.22, Ninja preferred. Objective-C++ only in `src/platform/mac/`.
- Layout:

  | path | what |
  |---|---|
  | `lib/clap` | submodule, free-audio/clap tracking `next`, see D14 |
  | `lib/catch2` | submodule, tests only |
  | `src/core` | platform neutral: plugin loading, host, queues, device model, validation |
  | `src/canvas` | tiny XRGB8888 software canvas + bitmap font, see D4 |
  | `src/platform/mac`, `src/platform/x11` | windows, main loop, blits |
  | `src/app` | `main`, argument parsing |
  | `example/` | the example plugin, see D9 |
  | `tests/` | Catch2 tests, see `plan.md` |

- `.clang-format` at the root (LLVM based, 4 space indent, 100 columns, braces on their own line for functions and classes).
  Include guards are `#ifndef`/`#define`, never `#pragma once`, in our own code.

## D2. The embedded hardware header

The PR's file is `include/clap/ext/draft/embedded-hardware.h` on
`defiantnerd/clap@embedded-hardware`. It is vendored as
`lib/embedded_draft/clap/ext/draft/embedded-hardware.h`, recording the upstream commit
in `lib/embedded_draft/README.md`. Its includes are relative (`"../../plugin.h"`),
which only resolve inside a clap tree, so the one local patch rewrites those five lines
to `<clap/...>` form; nothing else changes. Code includes it as
`#include "clap/ext/draft/embedded-hardware.h"` with `lib/embedded_draft` on the path.
When the PR lands, delete the directory and include the real header.

Superseded by D14: the PR landed, the copy is gone.

The header needs `clap/color.h`, `CLAP_EVENT_IS_LIVE` and the event registry, all in
CLAP 1.2.x, so 1.2.10 is enough.

## D3. Native windowing

- **macOS:** Cocoa. One `NSWindow` per view. clap.gui is embedded with
  `CLAP_WINDOW_API_COCOA` into an `NSView`; a plugin which only floats gets
  `set_transient`. Timers via `CFRunLoopTimer`; fds via `CFFileDescriptor` (rare on mac,
  but cheap).
- **Linux: raw Xlib, no toolkit.** clap.gui's Linux api is `CLAP_WINDOW_API_X11` and
  wants an X11 window id to reparent into, so X11 is unavoidable; GTK would add a big
  dependency and its own loop only to hand us an X window we can make directly. Xlib
  plus optional XShm (libXext) for blits is all we link. The main loop is our own
  `poll()` over the X connection fd, the fds plugins register through
  `clap.posix-fd-support`, and the next `clap.timer-support` deadline. JUCE and most
  other Linux CLAP guis need both of those host extensions to run at all, so they are
  first class, not optional.
  On a Wayland desktop the host runs under Xwayland, as every X11 plugin gui must.
- No GTK, no SDL, no Qt.

## D4. Host-drawn views share one software canvas

The embedded handheld and the remote controls page are drawn by the host, not the
plugin. Both draw into an XRGB8888 buffer with a small software canvas (`src/canvas`:
fill, rect, line, circle, blit, scale, an embedded public domain 8x8 bitmap font).
Each platform only blits the buffer and turns mouse and key events into canvas
coordinates. That keeps the per-platform code to a window, a blit and an event pump,
makes the views identical on both platforms, and lets tests render a view headlessly
and check pixels. pixels/2 is XRGB8888 too, so the plugin's frame drops straight into
the handheld's screen area.

The handheld goes one step further, so it does not look pixelated on a Retina screen.
Its window asks for `highResolution`: on macOS its canvas has the backing scale's
pixels (2x), and `paint` gets that scale; X11 stays at 1. It draws through `Painter`
(`src/canvas/painter.h`): anti-aliased round rects, circles, lines, arcs, gradients and
soft shadows from signed distances, in logical units at any scale, with text from Inter
SemiBold (OFL, embedded at build time) rasterised by stb_truetype (public domain). Both
are vendored in `lib/`. The device's screen is the exception, on purpose: its contents,
including the host menu and TEXT lines, are drawn in the screen's own pixels with the
bitmap font, then scaled up as sharp blocks. The case is drawn once per scale and
reused, so a 60 Hz screen costs a copy and the moving parts. The remote controls view
still draws at 1x with the bitmap font.

## D5. Audio and MIDI: native backends

Written directly against each platform's api, behind two small interfaces
(`AudioBackend`, `MidiInput`) in `src/core`:

- macOS: CoreAudio (an AUHAL output unit) and CoreMIDI.
- Linux: JACK for both audio and MIDI (user's choice over ALSA). One client,
  `dev_embedded_host`, with two output ports auto-connected to the first physical
  playback ports and one MIDI input port connected to every physical MIDI source (or
  the one `--midi-in` names). Linked against libjack; on a PipeWire desktop it runs
  through PipeWire's JACK layer (`pw-jack dev_embedded_host ...`, or PipeWire's libjack
  on the loader path), so no jackd is needed.

This keeps third-party code to clap and Catch2, and Linux to libjack. RtAudio and
RtMidi were the first choice; adding them was declined, so Windows will need WASAPI and
WinMM backends of its own (D13).

- The backend owns the sample rate and buffer size: JACK's server sets them, so the
  plugin is activated with what the backend reports and `--sample-rate` /
  `--block-size` are requests a backend may ignore (CoreAudio honours them). A JACK
  buffer size change deactivates and reactivates the plugin on the main thread.
- Output: default device, stereo, 48 kHz, 256 frames unless overridden or set by JACK.
- Inputs: the plugin's input ports get buffers of zeros; nothing is opened for capture.
- MIDI: every input port is opened by default (`--midi-in` to pick) and delivered as
  `CLAP_EVENT_MIDI` or converted to `CLAP_EVENT_NOTE_ON/OFF` per the plugin's note
  port dialect. CoreMIDI messages arrive on their own thread and go through a lock-free
  SPSC queue to the audio thread; JACK MIDI arrives inside the process callback with
  frame offsets and goes straight into that block's events, sample accurate. A
  computer keyboard note mode is not in phase 1.
- `--audio null` runs the process loop from a timer thread with no device, for CI and
  for machines whose sound is awkward.

## D6. Threads

- **main:** the platform loop; all `[main-thread]` CLAP calls; GUIs; the embedded
  host's main-thread delivery, `process_main_thread`, displays.
- **audio:** the audio backend callback (AUHAL render or JACK's process thread);
  `process()`.
- **MIDI:** on macOS the CoreMIDI thread, which only pushes into a queue; on Linux none,
  JACK MIDI is read on the audio thread.
- Main to audio: SPSC queues for param changes, embedded input events, and commands.
  Audio to main: SPSC queues for param outputs and embedded output events. No locks on
  the audio thread. `clap.thread-check` answers from a thread id recorded at start.

## D7. Command line

```
dev_embedded_host [options] <path.clap>
  --plugin-id <id>       which plugin in a multi-plugin bundle (default: first)
  --list                 list the plugins in the bundle and exit
  --print                print descriptor, extensions, ports, params, remote pages,
                         embedded info; then exit
  --validate             run the embedded hardware conformance checks headless and
                         exit non-zero on failure (implies --print)
  --clapgui              show the plugin's own gui (default when no view is given)
  --embeddedgui          show the emulated handheld
  --remotecontrols       show the remote control pages
  --all                  all three
  --audio <native|null> --sample-rate <hz> --block-size <n>
  --midi-in <name|index|none>
  --screen <WxH>         handheld display size, default 640x480 (only 640x480 for now)
```

View flags combine; each opens its own window and they share one plugin instance.

## D8. The emulated device

One device, "Dev Embedded Host / Emu Handheld" (`model_id`
`org.example.dev-embedded-host.handheld`), drawn as a wide landscape handheld with a 4:3
screen filling most of its height, a dark case and a grey plate round the screen:

| panel | face | elements |
|---|---|---|
| Main | FRONT | 640x480 GRAPHIC display (role SCREEN, XRGB8888); d-pad; face buttons S/E/W/N labelled B/A/Y/X; two analog sticks (STICK_L, STICK_R, 2 axes) under the d-pad and the face buttons, each with a click (L3, R3) and a ring round it lit by one RGB light (an LED_RING of one pixel); SELECT and START (SE, ST), MENU (M); one RGB status LED |
| Shoulders | TOP | L1, R1 at the front edge, L2, R2 (triggers) behind them |
| (none) | | one RUMBLE motor on Main, shown by shaking the screen bezel |

Ids are fixed constants, roles as the header defines, millimetre geometry from a
plausible 152 x 73 mm case with an 80 x 60 mm screen. The window draws every millimetre at
the screen's pixel pitch (8 px/mm), so the screen stays 1:1 and the controls keep their
true size beside it. MENU is HOST_SHARED: it opens a small host overlay, which
exercises FOCUS 0/1 and RESET. L2 and R2 are 42 and 43; the sticks are 90 (L), 91 (L3), 92 (R), 93 (R3), and their rings 94 and 95,
children of the sticks. There is no encoder: 50 to 52 are retired.

Keyboard binding (shown in the window's footer):

| key | element |
|---|---|
| arrows | d-pad |
| X / Z / S / A | face east (A) / south (B) / north (X) / west (Y) |
| Return / Right Shift | START / SELECT |
| Escape | MENU |
| Q / W, 1 / 2 | L1 / R1, L2 / R2 |
| T F G H , V | left stick up / left / down / right, L3 |
| I J K L , M | right stick up / left / down / right, R3 |

Stick keys push full throw, diagonals onto the gate's circle (0.707 each way). Mouse
clicks on the drawn controls press them too; a stick follows a left drag to the edge of
its well and springs back on release, and a right click is its click. `--screen` is parsed now but only
640x480 is accepted until the device model is made size-driven.

## D9. Example plugin: "Saw Filter"

`example/`, built as `saw_filter.clap`, MIT, no dependencies beyond clap and our
canvas. Eight voice polyphonic saw (PolyBLEP) into a 2-pole SVF low pass. Four params:
cutoff, resonance, release, volume. Extensions: audio-ports, note-ports, params, state,
gui, remote-controls (one page with the four params), and embedded-hardware. Its own gui
uses the same canvas library and is blitted into an `NSView` / X11 child window (it
registers its X fd with the host's posix-fd-support and uses timer-support), which keeps
the plugin free of any toolkit.

On a host with the extension it claims the screen with pixels/2, draws the four params
and a scope, d-pad selects and adjusts a param, face buttons play notes, an encoder (if
the device has one) moves the selected param, the status LED lights on note on, START
triggers a short rumble. The selected param's value shows on the encoder's LED ring, or
on the right stick's when there is no encoder: lit up to the value on a ring of many
pixels, or one light in the param's colour, brighter as the value rises. The left stick's
ring is a dim rainbow brightest where the stick points, or with one light dim white at
rest and the hue of the stick's direction when pushed. The left stick's AXIS goes to both threads: in
process() it bends the pitch +-2 semitones (x) and sweeps the cutoff +-2 octaves (y);
on the main thread it is drawn. The right stick's goes to the main thread only, where a
flick up or down selects a param and a flick sideways nudges it a tenth. L3 resets the
octave, R3 the selected param. The screen shows both sticks in two small pads. In a
host without it, it is a plain CLAP.

## D10. Validation mode

`--validate` loads the plugin in a headless host with the emulated device and no audio
device, and walks the extension: struct sizes; descriptor feature; opt-in through the
event registry; no input_routing call before opt-in; input_routing/output_routing for
every element and event type with legal flag values; display_get_preferred_api/size;
display_open with pixels/2; display_render into a guarded buffer (checks nothing writes
outside it); process with RESET then scripted button, encoder and stick events on both
threads; every output event checked for space id, size, known element, routed thread,
legal ranges; suspend/resume; destroy. It prints a pass/warn/fail line per check and
exits non-zero on any fail. Plugins without the extension get a short report and pass.

## D11. Tests

Catch2 v3 (submodule). Unit tests for the canvas, queues, MIDI conversion, CLI parsing,
the device model (ids unique, roles valid, struct layout), and the embedded host's
routing and RESET rules. Integration tests run the host binary against the example plugin
(`--print`, `--validate`, and an offline render that checks a held note makes sound and a
lower cutoff makes it darker). GUI views render headlessly through the canvas and are
checked by pixel probes. Real windows are covered by a short manual checklist in
`plan.md`. ctest runs everything on both platforms.

## D12. Retired

Was a note on one developer's Linux build machine; nothing about the host.

## D13. Windows port, analysis only

Not built now. What it would take:

- **Loading:** `LoadLibraryW` / `GetProcAddress` for `clap_entry`; `.clap` is a DLL.
- **Windows:** Win32, one `HWND` per view; clap.gui with `CLAP_WINDOW_API_WIN32`. The
  canvas blits with `StretchDIBits`. Keyboard via `WM_KEYDOWN`/`WM_KEYUP` with scan codes.
- **Loop:** a standard message loop; `timer-support` with `SetTimer`; no
  `posix-fd-support` (plugins do not use it on Windows).
- **Audio/MIDI:** new `AudioBackend` and `MidiInput` implementations, WASAPI shared
  mode and WinMM (`midiInOpen`), each about the size of the JACK one; JACK itself also runs on Windows, so the JACK backend could serve there too.
- **Clock:** `QueryPerformanceCounter` for `get_time_ns`.
- **Build:** MSVC or clang-cl; the platform layer is about the size of the X11 one
  (~800 lines) plus the two backends. The core, canvas, example plugin (plus a Win32 gui shim) and tests port
  unchanged. The embedded header is already ABI-clean on 32 and 64 bit.

Estimate: one phase of similar size to the Linux one.

## D14. The merged extension, `clap.embedded-hardware/2`

The extension was merged into free-audio/clap's `next` branch (CLAP 1.2.11) as
`include/clap/ext/draft/embedded-hardware.h`, reworked from the PR's `/1`. `lib/clap`
now tracks `next` (`branch = next` in `.gitmodules`), `lib/embedded_draft` is deleted,
and code includes `<clap/ext/draft/embedded-hardware.h>` from clap itself.

What changed in the host:

- **Devices.** The host lists devices, each with panels and elements. The handheld is
  one device (id 3, `DEVICE_HOST`); its panels carry `device_id`. Device, panel and
  element ids share one space, which the emulated ids already did.
- **Details.** Per-kind data (pixel count, ring arc, display size and colour format,
  stick axes, encoder steps, rumble steps) left `element_info` for detail structs read
  with `get_element_detail()`. The device model keeps a `Details` record per element,
  and the host copies a detail into the plugin's struct, zeroing the rest of a larger
  one and refusing a smaller one (a validate check).
- **State.** `get_input_state()` takes an event type and fills that event, built by the
  same code that builds a RESET's replay, so the two always agree.
- **SWITCH** replaces POSITION.
- **pixels/2.** The plugin always draws at the display's own size (no preferred size).
  `display_render` returns RENDERED, UNCHANGED or FAILED. With RENDERED the plugin may
  list damage rects; the host copies only those to the screen, as a host on a slow bus
  would, so a plugin that under-reports damage shows it. Validate checks the result
  codes and that every rect is inside the canvas. `buffer_age` stays 1 across UNCHANGED
  and drops to 0 after FAILED.
- **Properties** are asked of the device or a panel by id.

Not used yet: removable devices and `hardware_changed` (the handheld never changes),
FACE_DETACHED panels, analog triggers. Real controllers plugged into the computer, shown
as `DEVICE_REMOVABLE` devices next to the handheld, are the natural next step.


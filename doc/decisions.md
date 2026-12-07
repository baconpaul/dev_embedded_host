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
  | `lib/stb` | stb_truetype, vendored, public domain |
  | `lib/fonts/inter` | Inter SemiBold, vendored, SIL OFL 1.1, embedded at build time |
  | `src/core` | platform neutral: plugin loading, the instance and its host, the session, queues, MIDI, presets, the poll loop, null audio |
  | `src/core/embedded` | the device model and the host side of the embedded extension |
  | `src/canvas` | tiny XRGB8888 software canvas + bitmap font, and `Painter` with Inter, see D4 |
  | `src/platform/mac`, `src/platform/x11` | windows, main loop, blits; CoreAudio and CoreMIDI on mac |
  | `src/platform/linux` | the JACK backend and its port picking |
  | `src/platform/key_maps.cpp` | both platforms' key tables, plain numbers so tests check each anywhere |
  | `src/app` | `main`, options, the `--print` report, validation, the four views and the code that runs them |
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
  plus optional XShm (libXext) for blits is all we link: XShm is used when CMake finds
  libXext and the server offers MIT-SHM, else `XPutImage`. The main loop is our own
  `poll()` over the X connection fd, the fds plugins register through
  `clap.posix-fd-support`, and the next `clap.timer-support` deadline. JUCE and most
  other Linux CLAP guis need both of those host extensions to run at all, so they are
  first class, not optional.
  On a Wayland desktop the host runs under Xwayland, as every X11 plugin gui must.
- No GTK, no SDL, no Qt.

## D4. Host-drawn views share one software canvas

The embedded handheld, the remote controls page and the preset browser are drawn by the
host, not the plugin. All three draw into an XRGB8888 buffer with a small software canvas (`src/canvas`:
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
and the preset browser draw through `Painter` with Inter in the same way, at the backing
scale, and repaint only the slots or regions that changed.

## D5. Audio and MIDI: native backends

Written directly against each platform's api, behind two small interfaces
(`AudioBackend`, `MidiInput`) in `src/core`:

- macOS: CoreAudio (an AUHAL output unit) and CoreMIDI.
- Linux: JACK for both audio and MIDI (user's choice over ALSA). One client,
  `dev_embedded_host`, with two output ports auto-connected to the first physical
  playback ports and one MIDI input port connected to every physical MIDI source (or
  the one `--midi-in` names). On a PipeWire desktop it runs through PipeWire's JACK
  layer (`pw-jack dev_embedded_host ...`, or PipeWire's libjack on the loader path), so
  no jackd is needed. JACK is optional: CMake looks for it through pkg-config and links
  libjack when it finds it; without it CMake warns and the Linux host has only
  `--audio null` and no MIDI.

This keeps third-party code to clap, Catch2, stb_truetype and the Inter font (D4), and
Linux to libX11, with libjack and libXext optional. RtAudio and RtMidi were the first
choice; adding them was declined, so Windows will need WASAPI and WinMM backends of its
own (D13).

- The backend owns the sample rate and buffer size: JACK's server sets them, so the
  plugin is activated with what the backend reports and `--sample-rate` /
  `--block-size` are requests a backend may ignore (CoreAudio honours them, converting
  to the device's rate). A JACK buffer size or sample rate change deactivates and
  reactivates the plugin on the main thread.
- Output: default device, stereo, 48 kHz, 256 frames unless overridden or set by JACK.
  CoreAudio follows a change of the default output device; with no output device left,
  or JACK shut down, the host says why and quits with exit code 1.
- Inputs: the plugin's input ports get buffers of zeros; nothing is opened for capture.
- MIDI: every input port is opened by default (`--midi-in` to pick) and delivered as
  `CLAP_EVENT_MIDI` or converted to `CLAP_EVENT_NOTE_ON/OFF` per the plugin's note
  port dialect. CoreMIDI messages arrive on their own thread with their host time
  stamps and go through a lock-free SPSC queue to the audio thread, which places each
  at its frame one block late, where it arrived in the block just gone by: a fixed
  block of latency, rather than every message jumping to frame 0. JACK MIDI arrives
  inside the process callback with frame offsets and goes straight into that block's
  events, sample accurate. A computer keyboard note mode is not in phase 1.
- `--audio null` runs the process loop from a timer thread with no device, for CI and
  for machines whose sound is awkward.

## D6. Threads

- **main:** the platform loop; all `[main-thread]` CLAP calls; GUIs; the embedded
  host's main-thread delivery, `process_main_thread`, displays.
- **audio:** the audio backend callback (AUHAL render or JACK's process thread);
  `process()`.
- **MIDI:** on macOS the CoreMIDI thread, which only pushes into a queue; on Linux none,
  JACK MIDI is read on the audio thread.
- Main to audio: an SPSC queue of param changes (`PluginInstance::paramIn_`), one of
  embedded input events (`EmbeddedHost::toAudio_`), and a `TripleBuffer` snapshot of
  the input state and unfocused panels, which the audio thread replays after its RESET
  (`EmbeddedHost::snapshot_`). CoreMIDI to audio: `midiQueue_`.
- Audio to main: an SPSC queue of the plugin's param outputs (`paramOut_`) and
  `fromAudio_`, a byte queue of its embedded output events, which vary in size.
- The rest are atomic flags: request_callback, restart, flush, process_main_thread and
  frame requests.
- The host takes no lock on the audio thread. The one way in is a plugin calling a
  `clap.gui` request (resize, show, hide, closed) from it: that is posted to the main
  loop, which on Linux takes a mutex.
- `clap.thread-check` answers main from the loop's thread id and audio from a
  thread-local flag set around `process()`.

## D7. Command line

```
usage: dev_embedded_host [options] <path.clap>
  --plugin-id <id>       which plugin in a multi-plugin bundle (default: first)
  --list                 list the plugins in the bundle and exit
  --print                print descriptor, extensions, ports, params, remote pages,
                         embedded info; then exit
  --validate             run the embedded hardware checks headless (implies --print)
  --print-presets        scan the bundle's preset providers, print what they find
  --clapgui              show the plugin's own gui (default when no view is given)
  --embeddedgui          show the emulated handheld
  --remotecontrols       show the remote control pages
  --presets              show the preset browser
  --params               show every param, by module, to inspect and edit
  --all                  all five views
  --audio <native|null>  audio output, null runs a timer with no device
  --sample-rate <hz>     requested sample rate (default 48000)
  --block-size <n>       requested block size (default 256)
  --midi-in <name|index|none>  midi inputs to open (default: all)
  --resolution <WxH>     the handheld's screen in pixels (default 640x480)
  --vertical-handheld    a portrait handheld, screen above the controls
  --housing-color <#rrggbb>  the handheld's case colour
  --run-for <seconds>    quit after this long
  -h, --help             this text
```

This is `usageText()` in `src/app/options.cpp`. View flags combine; each opens its own
window and they share one plugin instance. `--list`, `--print`, `--validate` and
`--print-presets` print and exit, so giving one with a view flag is an error. Several
of them may be given together and run in the order list, validate, print (skipped when
validate has printed the report), print-presets. Each opens the bundle and closes it
again, so entry init never runs twice at once, and the exit code is the first failure.
`--validate` exits 1 on any FAIL.

## D8. The emulated device

One device, "Dev Embedded Host / Emu Handheld" (`model_id`
`org.example.dev-embedded-host.handheld`), drawn as a wide landscape handheld with a 4:3
screen filling most of its height, a dark case and a grey plate round the screen:

| panel | face | elements |
|---|---|---|
| Main | FRONT | 640x480 GRAPHIC display (role SCREEN, XRGB8888); d-pad; face buttons S/E/W/N labelled B/A/Y/X; two analog sticks (STICK_L, STICK_R, 2 axes) under the d-pad and the face buttons, each with a click (L3, R3) and a ring round it lit by one RGB light (an LED_RING of one pixel, roles LED_STICK_L and LED_STICK_R, arc start 0 and sweep 0); SELECT and START (SE, ST), MENU (M); one RGB status LED |
| Shoulders | TOP | L1, R1 at the front edge, L2, R2 (triggers) behind them |
| (none) | | one RUMBLE motor on Main with NO_GEOMETRY, shown by shaking the whole case |

Ids are fixed constants, roles as the header defines, millimetre geometry from a
plausible 152 x 73 mm case with an 80 x 60 mm screen. The window draws every millimetre at
the screen's pixel pitch (8 px/mm), so the screen stays 1:1 and the controls keep their
true size beside it. MENU is HOST_SHARED: it opens a small host overlay, which
exercises FOCUS 0/1 and RESET. Its items are Resume, Suspend device (Wake device while
suspended) and Quit plugin; the d-pad moves through them, A, B or START picks one, MENU
closes it, and a click picks one too. While it is open the host takes the Main panel's
inputs. L2 and R2 are 42 and 43; the sticks are 90 (L), 91 (L3), 92 (R), 93 (R3), and their rings 94 and 95,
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
| F5 | suspend / wake the device (not an element) |

Stick keys push full throw, diagonals onto the gate's circle (0.707 each way). Mouse
clicks on the drawn controls press them too; a stick follows a left drag to the edge of
its well and springs back on release, and a right click is its click.

The geometry is built round the screen's shape, not its pixel count: these are made up
devices, and the case is a picture to put the plugin's frame in. `--resolution WxH` (128 to
4096 a side) fits the screen, aspect kept, into an 80 x 60 mm box; the landscape case keeps
36 mm of controls each side of it and is at least 73 mm deep, deeper for a taller screen,
with everything centred. The case is drawn at 8 points a millimetre, so 640x480 is 1:1,
shrunk to fit when the window would be wider than 1440 or taller than 900 points (a 14 inch
laptop less its menu and title bars). The screen's contents, the host menu included, are
drawn in its own pixels and scaled into the screen's rect by area averaging
(`Painter::pixelsSmooth`), which copies whole number scales exactly, so 1:1 and a 2x display
stay sharp and any other scale blurs rather than drops pixels.

`--vertical-handheld` is a second form, "Emu Handheld Vertical"
(`org.example.dev-embedded-host.handheld-vertical`), after the RG35XX Pro: portrait, the
screen at the top, the d-pad and the face buttons under it with MENU between them and
SELECT and START below MENU, the sticks at the bottom with the status LED between them.
Same ids and roles, the same Shoulders panel, but no stick rings (94 and 95 are absent), so
it tests a plugin against a device with fewer outputs. Its face buttons have coloured
letters (X blue, Y green, A red, B yellow). Its default housing is a clear teal
(`#2aa59b`), drawn translucent: the board, the screws and the controls' wells show through,
which is the host's own drawing (`Device::translucentHousing`), not something the extension
describes. The key help folds onto short lines under a narrow window.

## D9. Example plugin: "Saw Filter"

`example/`, built as `saw_filter.clap`, MIT, no dependencies beyond clap and our
canvas. Eight voice polyphonic saw (PolyBLEP) into a 2-pole SVF low pass. Resonance
stops at a Q of 8, which rings without screaming, and the output goes through a tanh
soft clip, so eight resonant voices at full volume stay below full scale. Four params:
cutoff, resonance, release, volume. Extensions: audio-ports, note-ports, params, state,
gui, remote-controls (one page with the four params), and embedded-hardware. Its own gui
uses the same canvas library and is blitted into an `NSView` / X11 child window (it
registers its X fd with the host's posix-fd-support and uses timer-support), which keeps
the plugin free of any toolkit.

Params cross between the main and audio threads through `ParamSync`
(`example/saw_filter/param_sync.h`), not a queue: one atomic value per param each way,
dirty masks, and gesture begin/end counts. It is wait-free, only each param's latest
value crosses, and a stalled thread loses no edit or automation and leaves no gesture
open.

On a host with the extension it claims the screen with pixels/2 and draws the four
params, a scope, a meter, the held keys and both sticks in two small pads. The face
buttons play notes (B root, A third, Y fifth, X octave, from middle C); L1 and R1 move
them down and up an octave, to three each way, and L3 puts the octave back. The d-pad
selects (up, down) and nudges (left, right) a param, SELECT steps to the next param, and
R3 resets the selected one to its default. An encoder, if the device has one, moves the
selected param and its push resets it. The status LED lights while a note is held, and
START sends a short rumble. MENU is left to the host.

Routing: the face buttons' BUTTON goes to process(), the left stick's AXIS to both
threads, and every other input it uses to the main thread; L2, R2 and MENU are routed
0. In process() the left stick bends the pitch +-2
semitones (x) and sweeps the cutoff +-2 octaves (y); on the main thread it is drawn. The
right stick's goes to the main thread only, where a flick up or down selects a param
and a flick sideways nudges it a tenth. Every output (the lights and the rumble) is
routed to the main thread; START arrives there, so its rumble leaves at once, and only
while the panel has focus and the device is awake.

The selected param's value shows on the encoder's LED ring, or on the right stick's when
there is no encoder: lit up to the value on a ring of many pixels, or one light in the
param's colour, brighter as the value rises. The left stick's ring is a dim rainbow
brightest where the stick points, or with one light dim white at rest and the hue of the
stick's direction when pushed.

The screen is cut into regions (header, a row per param, scope, sticks, meter, keys).
display_render compares the state with the last frame it drew: nothing changed returns
UNCHANGED; with `buffer_age` 1 and room in `damage_capacity` it redraws only the changed
regions and lists them as damage rects; otherwise it redraws the whole canvas. In a
host without the extension it is a plain CLAP.

## D10. Validation mode

`--validate` loads the plugin in a headless host with the emulated device and no audio
device, prints the `--print` report, activates it at 48 kHz and runs process() on one
thread of its own, as an audio callback would. Then it walks the extension
(`src/app/validate.cpp`), one PASS, WARN or FAIL line per check:

- a plugin with neither the plugin side nor the opt in: a button pressed and released
  must reach neither thread; it passes with that short report (a WARN if it lists the
  feature anyway)
- descriptor feature: a WARN for the plugin side without the `embedded-hardware`
  feature
- plugin side: every function of `clap_plugin_embedded_hardware` set; a null one fails
- opt in: the plugin asked the event registry for the space, in init() or later; a
  plugin side with no opt in fails
- host gating: no event and no routing call before the opt in and init() returning
- routing: input_routing and output_routing for every element and event type, with
  only the two route bits; a WARN when every input is routed 0
- for each display offered: the preferred api (a FAIL for true with no api, a WARN for
  one the host does not offer), and display_open with pixels/2 (a WARN if declined)
- display render: a display_render after display_set_visible(true) which returns
  RENDERED and writes nothing outside its guarded buffer or damage array
- RESET at the first process(), and on the main thread when anything is routed there
- scripted inputs: every button but MENU pressed and released, every encoder turned
  (the handheld has none), every stick moved and centred, then the host menu opened
  and closed over a held button; routed inputs must arrive
- process: no CLAP_PROCESS_ERROR
- process_main_thread: a WARN if the plugin asks for it on every idle pass
- suspend/resume: no render, no lit output or rumble and no visible display while
  asleep; a RESET on each thread and a render after resume
- from the whole run: outputs before delivery (WARN), output events legal, PIXELS
  `header.size`, element ids known, outputs only from routed threads, set_pixels only
  where routed to the main thread, nothing refused by the output queue, frame requests
  only for open displays (WARN), render results, damage rects inside the canvas,
  get_element_detail and get_input_state given room, every `[main-thread]` host call
  on the main thread, no re-entrant call
- destroy: every display closed and every output taken back, without a problem

It ends with a count line and exits 1 on any FAIL. Struct layout is checked by the
unit tests, not here.

## D11. Tests

Catch2 v3 (submodule). Unit tests for the canvas, queues, MIDI conversion, CLI parsing,
the device model (ids unique, roles valid, struct layout), and the embedded host's
routing and RESET rules. Integration tests run the host binary against the example plugin
(`--print`, `--validate`, and a short `--run-for` run of each view). The offline render
checks, that a held note makes sound and a lower cutoff makes it darker, are unit tests
on the plugin's own code (`tests/saw_filter_test.cpp`), not a run of the binary. GUI
views render headlessly through the canvas and are checked by pixel probes. Real windows
are covered by a short manual checklist in `plan.md`. ctest runs everything on both
platforms, but the runs which open a window skip without a display (the host exits 77
when it cannot open one, on either platform), the JACK
port tests build only on Linux, and the runs against an installed plugin
(`DEH_TEST_PLUGIN`) skip when it is not there.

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

## D15. Review fixes

A full code review, the changes made from it, and two things the build already had which
no entry recorded. The entries above were brought in line where they describe the build
as it is; the choices are here.

- **Presets** (already built, recorded now). `--presets` opens a fourth view, a preset
  browser over the plugin's `clap.preset-discovery` factory, so `--all` opens four. It
  scans on a thread of its own, caches the result per plugin id and version (under
  `~/Library/Caches` or the XDG cache dir), loads through `clap.preset-load`'s
  `from_location`, and follows presets the plugin loads itself. `--print-presets` scans
  and prints without the cache. Both test a plugin's presets without a DAW.
- **Displays only when shown** (already built, recorded now). The plugin's displays are
  made visible and rendered only while the handheld is open, so the other views don't
  pay for a screen nobody sees.
- **Print modes stand alone.** A print mode given with a view is an error rather than
  quietly winning, and several print modes run in a fixed order (D7).
- **CoreMIDI timing.** Messages keep their CoreMIDI time stamps and land one block late
  at their own frame (D5), rather than all at frame 0 of whichever block takes them.
- **ParamSync in Saw Filter.** Params cross threads as latest values in atomics (D9)
  rather than through a queue, which could fill and drop an edit.
- **XShm.** The X11 views blit through XShm when libXext is found, as D3 always said.
- **Licence header.** Every source file starts with the same 14-line MIT header naming
  the project and its repository, so a file copied out keeps its terms.
- **Hidden symbols.** The example plugin and the canvas it links build with hidden
  visibility (and `--exclude-libs,ALL` on Linux), so `saw_filter.clap` exports only
  `clap_entry` and its canvas can't clash with a host's.
- **Positional keys on X11.** Keys map from evdev keycodes, as the mac table maps
  virtual key codes, so the handheld's keys sit in the same place on any layout; a
  server without evdev keycodes falls back to keysyms.
- **Quitting on macOS.** The host handles `kAEQuitApplication` itself, holds the event
  while the plugin shuts down in order, then answers it, so logout and restart wait for
  it rather than being cancelled by a refused terminate.
- **EmbeddedHost in four files.** `embedded_host.cpp` (lifecycle, routing, input and
  RESET), `embedded_displays.cpp`, `embedded_outputs.cpp` and
  `embedded_host_functions.cpp` (the `clap_host_embedded_hardware` table), one class
  cut by job so each part reads on its own.
- **Hostile plugins.** A null function in `clap_plugin` refuses the plugin, an
  extension with a null function is treated as absent, and so is the embedded plugin
  side (validate fails it); the plugin and preset factories are checked the same way.
  Audio ports and their channels are capped at 64, and more fails activation, so a
  plugin can't make the host allocate whatever it reports; note ports stop at 64.
- **One audio thread in validate.** process() runs on one persistent thread for the
  whole validation, not a new one per block, so thread-check and a plugin's
  thread-local state see one audio thread, as in a real host.
- **Preset cache format 2.** The cache ends with an `end` line and numbers must be plain
  digits that fit, so a file cut short at a line boundary is refused and rescanned rather
  than read as a smaller index; version 1 caches are rescanned once.
- **Sanitizer builds.** `DEH_SANITIZE` builds every target, the plugin included, with
  address, undefined or thread sanitizers, so a ThreadSanitizer run covers the audio
  thread handoffs without hand-written flags.

## D16. The params view

`--params` opens a fifth view, so `--all` opens five. It is laid out like the preset
browser: every param on the left, folded by its `module` path (split on `/`, empty parts
dropped), in the plugin's own order rather than sorted, since that order is usually the
one the plugin means. Groups start closed; Open all and Close all fold the lot, and a
group's fold survives a rescan. Hidden params are listed, dimmed.

The panel on the right shows the selected param's id, range, default, value and flags,
a slider across the whole range (stepped params snap, Shift drags fine, a double click
resets) and a type-in. The type-in is offered when the plugin turns its own text for the
current value back into a value, which is the only way to learn that `text_to_value`
works short of a flag clap does not have. Text the plugin can't read leaves the field
open with an error; out of range values are held to the range.

The platforms deliver physical keys, not text, so the type-in maps keys through a US
layout (`keyChar`). That covers numbers, units and names; anything else needs real text
input from the platform, which no view has needed until now.

The view follows the plugin's own edits: a `CLAP_EVENT_PARAM_GESTURE_BEGIN` from process
or a main thread flush reaches observers as `paramGestureBegan`, and the view selects that
param, opens its module and centres it when it was out of view. Host edits carry no
gesture, so the view's own slider never triggers it, and a drag or type-in under way in
the view is left alone. Gesture ends are not passed on; nothing needs them yet.

## D17. The Windows port

Built as D13 sketched, with MSVC (VS 2022) and Ninja:

- **Platform** (`src/platform/win32`): one top level `HWND` per view. The clap parent is the
  window itself (`CLAP_WINDOW_API_WIN32`, physical pixels, `set_scale` from the monitor's
  dpi); a dpi change leaves its size alone, as the plugin's size is in physical pixels.
  Canvas windows keep logical sizes and draw at the monitor's scale through
  `SetDIBitsToDevice`, following `WM_DPICHANGED`. Keys come as set 1 scan codes
  (`keyFromWin32Scancode`), which for the main block are linux input codes, so the table
  leans on the evdev one and adds the E0 arrows and keypad enter.
- **Loop:** our own timer schedule on `MsgWaitForMultipleObjectsEx`, under
  `timeBeginPeriod(1)` so a 17 ms tick is not rounded to 31. Posted work is a window
  message to a message only window, plus a 10 ms `SetTimer` on it, so timers and posted
  work keep running while Windows or a plugin runs a modal loop (a window drag, a popup
  menu). No `posix-fd-support`: the host does not offer it on Windows, and `PollMainLoop`
  there waits on a condition variable and refuses fds.
- **Manifest:** per monitor v2 dpi awareness, and UTF-8 as the process code page, so
  argv, `std::filesystem` and `fopen` all take the UTF-8 strings the rest of the code uses.
  `main` initialises OLE, a single threaded apartment as plugin guis expect.
- **Audio:** shared mode WASAPI, event driven, stereo float at the requested rate with
  `AUTOCONVERTPCM`, like the mac output unit converting. A default device change or a
  lost device reopens the stream on the new default from the main thread poll. The audio
  thread joins MMCSS "Pro Audio". The host clock for MIDI placement is the performance
  counter.
- **MIDI:** WinMM `midiInOpen`, one handle per selected input. Inputs may call back on
  different threads, so delivery into the single producer queue is serialised with a
  spin flag. WinMM inputs are exclusive; one held by another program is skipped with a
  message.
- **Close:** Ctrl+C works through the existing SIGINT path; closing the console window is
  caught with a console control handler, which posts the quit and waits for the shutdown.
- **Saw Filter:** a Win32 child window with its own `SetTimer`; it asks the host for no
  timer support on Windows. The class is unregistered with the last view so an unloaded
  dll leaves nothing behind.
- **Tests:** ctest has no `sh` on Windows, so `tests/expect_output.cmake` does the same job
  and skips by printing a line the tests match with `SKIP_REGULAR_EXPRESSION`. The smoke
  tests look for Six Sines, then Surge XT, in `%CommonProgramFiles%/CLAP`. The dangling
  symlink preset test skips without developer mode, which Windows needs to make one.

Not done: clang-cl and MinGW builds, ASIO, and a log-off or shutdown with windows open
(Windows sends those console events only to processes without windows).

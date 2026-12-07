# dev_embedded_host

**A note before you start.** This is a developer tool, and it is itself very much under
development. Right now it is the product of an LLM-assisted sprint: I have tested it, and the
code has had one review pass, but it is still a work in progress. Don't run a show on it,
expect it to change often, pull updates regularly, and come and chat about it on the
sndstation Discord.

A CLAP test host for macOS, Linux and Windows which shows a plugin's own gui (`clap.gui`), its
remote control pages, its presets, and an emulated handheld for the
`clap.embedded-hardware/2` draft extension, as merged into clap's `next` branch. It ships an
example plugin, Saw Filter, which uses the gui, remote controls and the handheld.

## Build

```sh
git submodule update --init
cmake -B build -G Ninja
cmake --build build
ctest --test-dir build
```

On Windows, build from a Visual Studio 2022 x64 developer prompt (MSVC; CMake and Ninja
come with Visual Studio). Windows 10 or later; nothing beyond the Windows SDK is needed.

macOS needs Xcode's command line tools. Linux needs the libX11 headers (`libx11-dev`).
JACK is optional and found through pkg-config (`pkg-config`, `libjack-jackd2-dev`); without
either, CMake warns and the host has only `--audio null` and no MIDI. libXext
(`libxext-dev`) is optional too: with it the views blit through XShm. On a PipeWire
desktop run the host through `pw-jack`.

`-DDEH_SANITIZE=address,undefined` or `-DDEH_SANITIZE=thread` builds everything, the
plugin and tests included, with those sanitizers. ctest names each Catch2 case (`unit: ...`,
`host: ...`). Tests which open a window skip when there is no display: the host exits 77
then. The installed-plugin tests look for Six Sines or Surge XT at each configure unless
`DEH_TEST_PLUGIN` names one.

## Run

```sh
build/dev_embedded_host "~/Library/Audio/Plug-Ins/CLAP/Six Sines.clap"   # the plugin's gui
build/dev_embedded_host --all build/saw_filter.clap                      # gui, remote controls, handheld, presets, params
build/dev_embedded_host --validate build/saw_filter.clap                 # embedded checks, exit 1 on failure
pw-jack build/dev_embedded_host --embeddedgui build/saw_filter.clap      # Linux
build\dev_embedded_host.exe --all build\saw_filter.clap                  # Windows
```

| option | |
|---|---|
| `--clapgui` | the plugin's own gui (the default) |
| `--remotecontrols` | the remote control pages, eight knobs a page |
| `--embeddedgui` | the emulated handheld |
| `--presets` | the preset browser |
| `--params` | every param, folded by module, with a slider and type-in |
| `--all` | all five on one plugin instance |
| `--list` | list the plugins in the bundle |
| `--print` | descriptor, extensions, ports, params, pages, embedded routing |
| `--validate` | run the plugin against the embedded hardware extension headless, with the `--print` report first |
| `--print-presets` | scan the bundle's preset discovery factory and print what it finds |
| `--plugin-id <id>` | pick a plugin in a multi-plugin bundle (default: the first) |
| `--audio native\|null` | audio output; null runs a timer with no device |
| `--sample-rate <hz>`, `--block-size <n>` | requests, 48000 and 256 by default (JACK sets its own) |
| `--midi-in <name\|index\|none>` | MIDI sources, all by default |
| `--resolution WxH` | the handheld's screen in pixels, 640x480 by default; the case is drawn round it |
| `--vertical-handheld` | a portrait handheld, screen above the controls, in clear teal |
| `--housing-color #rrggbb` | the handheld's case colour |
| `--run-for <s>` | quit after a while, for scripts |
| `-h`, `--help` | the usage text |

The view options combine, and each opens a window on the same plugin instance. The print
options (`--list`, `--print`, `--validate`, `--print-presets`) print and exit, so they can't
be given with a view option. Several of them can be given at once; they run in the order
list, validate, print, print-presets, and the exit code is the first failure.

Audio inputs are fed silence. MIDI comes from CoreMIDI on macOS, JACK MIDI on Linux and
WinMM on Windows. Windows audio is shared mode WASAPI on the default output, converted to
the requested rate, and follows the default device when it changes.

## The handheld

| key | control |
|---|---|
| arrows | d-pad |
| X Z S A | face A (east), B (south), X (north), Y (west) |
| Return, Right Shift | START, SELECT |
| Escape | MENU, opens the host menu |
| Q W, 1 2 | L1, R1, L2, R2 |
| T F G H, V | left stick up, left, down, right; L3 |
| I J K L, M | right stick up, left, down, right; R3 |
| F5 | suspend / wake the device |

Keys go by position, so on a non-US layout they are where a US keyboard has them (on X11,
when the server has evdev keycodes). The
mouse clicks buttons, drags a stick, and right-click clicks a stick (L3, R3). A rumble
shakes the whole case.

MENU opens the host's menu over the screen: Resume, Suspend device (Wake device while
suspended) and Quit plugin. The d-pad moves through it, A, B or START picks an item, and
Escape closes it; a click on an item picks it too. While it is open the host has the main
panel's buttons and the plugin's outputs there lose focus.

Each stick sits in a ring lit by one RGB light the plugin sets, so the whole ring is one colour.

`--resolution` sets the screen's pixels and nothing else about the window: the screen keeps
its aspect inside the same 80 x 60 mm of case, the case widens or deepens only for a
different shape, and the plugin's frame is scaled into the screen with each pixel averaging
what it covers. The case is drawn at 8 points a millimetre, which shows 640x480 at 1:1, or
smaller when that would be bigger than 1440 x 900; the host prints the screen's scale, such
as `screen 1024x768 at 63%`.

`--vertical-handheld` is a portrait device in the style of an RG35XX Pro: the screen on
top, the d-pad, MENU, SELECT, START and the face buttons under it, and the two sticks at
the bottom. It has the same element ids as the wide one, but its sticks have no lights, so
a plugin sees no LED_STICK_L or LED_STICK_R. Its case is clear teal with the board and
screws showing through; `--housing-color` changes the tint.

The plugin's displays are only drawn while the handheld is open, so the other views don't
pay for a screen nobody sees.

In Saw Filter the face buttons play a chord's notes (B root, A third, Y fifth, X octave)
and L1 and R1 move them down and up an octave; L3 puts the octave back. The d-pad picks a
param (up, down) and nudges it (left, right), SELECT steps to the next param, and R3
resets the selected one. START rumbles. MENU is left to the host. The left stick bends the
pitch (x) and sweeps the filter (y); the right stick flicks up and down through the params
and sideways to nudge one. The right ring takes the selected param's colour, brighter as
its value rises; the left is dim white at rest and takes the hue of the way the stick
points.

## Remote controls

Eight knobs a page, from the plugin's `clap.remote-controls` pages, or its first params
when it has none. Drag a knob up and down to turn it, with Shift for fine steps; a double
click puts it back to its default and the wheel steps the knob under the pointer. The page
tabs and arrows change page, as do Left, Right and Tab (Shift-Tab back). 1 to 8 select a
knob, and Up and Down step the selected one. A read-only param is drawn dimmed and can't
be edited.

## Presets

`--presets` opens a browser over what the plugin's `clap.preset-discovery` factory finds.
Scan walks every provider's locations on a thread of its own (Cancel stops it, Rescan
walks them again); the list groups by path or by category. Double click a preset, or
select it and press Load, to load it through the plugin's `clap.preset-load`. When the
plugin loads a preset itself, from its own browser, the list follows.

A scan is cached per plugin id, in `~/Library/Caches/dev_embedded_host/presets` on macOS
and `$XDG_CACHE_HOME/dev_embedded_host/presets` (or `~/.cache/...`) on Linux, and the
browser opens from the cache when it was made by the same plugin version.
`--print-presets` scans without the cache and prints the providers, locations, presets
and any errors.

## Params

`--params` lists every param, folded by its module path in the plugin's own order; the
header shows how many there are, in how many modules, and how many are hidden (those are
dimmed). Click a module to fold it, or use Open all and Close all. Click a param, or move
with Up and Down, to see its id, range, default, value and flags. Drag the slider to set
it (Shift for fine, double click for the default), or use the wheel over it or Left and
Right. When the plugin reads back its own value text, click the field or press Return to
type a value, then Return to set it or Escape to leave it; the keys map through a US
layout.

When the plugin begins an edit itself, from its own gui or its hardware, the params view
jumps to that param, opening its module and scrolling it into view, unless you are
typing or dragging there. Run `--params --clapgui` to inspect whatever you touch in the
plugin's gui.

## Fonts

Text uses Inter (SIL OFL 1.1, `lib/fonts/inter`) drawn by stb_truetype (public domain,
`lib/stb`).

## Docs

- `doc/decisions.md`: the design and why
- `doc/plan.md`: the phases, the tests and a manual checklist
- `doc/header_notes.md`: ambiguities found in the draft header

MIT licensed, see `LICENSE`.

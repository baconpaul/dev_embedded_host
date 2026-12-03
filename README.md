# dev_embedded_host

**A note before you start.** This is a developer tool, and it is itself very much under
development. Right now it is the product of an LLM-assisted sprint: I have tested it, but I
have not yet reviewed the code. So treat it as a work in progress. Don't run a show on it,
expect it to change often, pull updates regularly, and come and chat about it on the
sndstation Discord.

A CLAP test host for macOS and Linux which shows a plugin's own gui (`clap.gui`), its
remote control pages, and an emulated handheld for the `clap.embedded-hardware/2`
draft extension, as merged into clap's `next` branch. It ships an
example plugin, Saw Filter, which uses all three.

## Build

```sh
git submodule update --init
cmake -B build -G Ninja
cmake --build build
ctest --test-dir build
```

macOS needs Xcode's command line tools. Linux needs libX11 and libjack headers
(`libx11-dev libjack-jackd2-dev`); on a PipeWire desktop run the host through `pw-jack`.

## Run

```sh
build/dev_embedded_host "~/Library/Audio/Plug-Ins/CLAP/Six Sines.clap"   # the plugin's gui
build/dev_embedded_host --all build/saw_filter.clap                      # gui, remote controls, handheld
build/dev_embedded_host --validate build/saw_filter.clap                 # embedded checks, exit 1 on failure
pw-jack build/dev_embedded_host --embeddedgui build/saw_filter.clap      # Linux
```

| option | |
|---|---|
| `--clapgui` | the plugin's own gui (the default) |
| `--remotecontrols` | the remote control pages, eight knobs a page |
| `--embeddedgui` | the emulated handheld |
| `--all` | all three on one plugin instance |
| `--print` | descriptor, extensions, ports, params, pages, embedded routing |
| `--validate` | run the plugin against the embedded hardware extension headless |
| `--list`, `--plugin-id <id>` | pick a plugin in a multi-plugin bundle |
| `--audio native\|null`, `--sample-rate`, `--block-size` | audio (JACK sets its own rate and size) |
| `--midi-in <name\|index\|none>` | MIDI sources, all by default |
| `--housing-color #rrggbb`, `--screen 640x480` | the handheld |
| `--run-for <s>` | quit after a while, for scripts |

Audio inputs are fed silence. MIDI comes from CoreMIDI on macOS and JACK MIDI on Linux.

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

The mouse clicks buttons, drags a stick, and right-click clicks a stick (L3, R3).

Each stick sits in a ring lit by one RGB light the plugin sets, so the whole ring is one colour.

In Saw Filter the left stick bends the pitch (x) and sweeps the filter (y); the right
stick flicks up and down through the params and sideways to nudge one. The right ring
takes the selected param's colour, brighter as its value rises; the left is dim white at
rest and takes the hue of the way the stick points.

Text uses Inter (SIL OFL 1.1, `lib/fonts/inter`) drawn by stb_truetype (public domain,
`lib/stb`).

## Docs

- `doc/decisions.md`: the design and why
- `doc/plan.md`: the phases, the tests and a manual checklist
- `doc/header_notes.md`: ambiguities found in the draft header

MIT licensed, see `LICENSE`.

# Plan

Phases of the first build, with what each delivers and how it is checked. Each
phase ends with a build and the tests on the platforms it touches, then a commit (or a
few). Choices referenced as D1..D13 are in `decisions.md`.

## Phase 0: decisions and plan

`doc/decisions.md`, `doc/plan.md`. Done when committed.

## Phase 1: setup

- `CMakeLists.txt`, `.clang-format`, `LICENSE` (MIT), `README.md`, `.gitignore`
- submodules: `lib/clap` (1.2.10, now `next`, D14), `lib/catch2`
- `lib/embedded_draft/` with the PR #526 header and its README (D2; removed in D14)
- a stub `dev_embedded_host` that parses args and prints them, a stub test target, so
  `cmake --build` and `ctest` run green on macOS
- **Check:** configure + build + ctest on macOS; a compile test which includes
  `clap/clap.h` and the draft header in C++ (static_asserts on a few struct sizes).

## Phase 2: first main on macOS (clap gui + audio + MIDI)

- `src/core`: bundle loading (`CFBundle` on mac, `dlopen` on Linux), entry/factory,
  plugin instance lifecycle, `clap_host_t` with log, thread-check, params, state,
  latency, audio-ports, note-ports, gui, timer-support, posix-fd-support.
- audio engine over CoreAudio (D5), silent inputs, MIDI in over CoreMIDI into an SPSC queue.
- `src/platform/mac`: NSApplication loop, a window that embeds the plugin gui and
  follows `request_resize`, timers.
- `--list`, `--print`, `--clapgui`.
- **Check:** unit tests (queues, MIDI to CLAP conversion, args); `--print` on Six Sines;
  manual: `dev_embedded_host "~/Library/Audio/Plug-Ins/CLAP/Six Sines.clap"` opens the gui
  and plays from a MIDI keyboard.

## Phase 3: main runs on Linux

- `dlopen` loader, `src/platform/x11`: poll loop with X fd, plugin fds, timers; the
  gui window via X11 embedding; a JACK audio + MIDI backend, run through `pw-jack` on the VM.
- **Check:** build and ctest on the VM; `--print` on a Linux CLAP (Surge XT or Six Sines
  built there, or the example plugin once phase 4 lands); manual gui check on the VM
  display. Any packages needed on the VM are listed for the user to install.

## Phase 4: example plugin

- `src/canvas` (D4) with tests.
- `example/saw_filter` (D9): DSP, params, state, note/audio ports, remote-controls,
  gui on Cocoa and X11, and the embedded-hardware plugin side.
- `--remotecontrols` view in the host (canvas based) since the plugin now has pages.
- **Check:** unit tests for the DSP (note makes sound, cutoff darkens, state round
  trips); `--print` lists the four params and the page; the host loads it with its gui.

## Phase 5: embedded api on macOS

- `src/core/embedded`: device model (D8), event registry, the host side of the
  extension, input/output routing, RESET/FOCUS rules, pixels/2 displays, set_pixels,
  rumble, text, suspend/resume, request_quit.
- the handheld view (canvas) with keyboard and mouse binding; `--embeddedgui`, `--all`.
- `--validate` (D10).
- **Check:** unit tests for routing and RESET rules against a fake plugin;
  `--validate` passes on the example plugin and reports "no extension" cleanly on Six
  Sines; view render tests (screen area holds the plugin's frame, pressed key shows);
  manual: play the example plugin from the handheld.

## Phase 6: Linux with the same

- the handheld and remote controls views on X11; the example plugin's X11 gui.
- **Check:** full ctest on the VM, `--validate` there, manual run on the VM display under `pw-jack`.

That ends the first phase of work.

## Test inventory

| test | kind | platforms |
|---|---|---|
| header compile + struct layout | unit | both |
| SPSC queue, event list | unit | both |
| MIDI bytes to CLAP events | unit | both |
| argument parsing | unit | both |
| canvas primitives and font | unit (pixel probes) | both |
| saw filter DSP: sound, cutoff, state | unit | both |
| device model: unique ids, legal roles, parents | unit | both |
| embedded routing, opt-in gate, RESET/FOCUS replay | unit with a fake plugin | both |
| handheld and remote views render | unit (pixel probes) | both |
| `--print` / `--validate` on saw_filter | integration (ctest runs the binary) | both |
| offline render: note sounds, cutoff darkens | integration | both |
| windows open, gui embeds, keys play | manual checklist | both |

## Manual checklist

1. `--clapgui` with Six Sines (mac) shows its gui; resizing follows; MIDI plays.
2. `--all` with saw_filter: three windows; turning a knob in the plugin gui moves the
   remote control; the handheld screen shows the change.
3. handheld: arrows select params, face buttons play, MENU overlay pauses input and
   resumes, START rumbles.
4. handheld: on a Retina screen the case, buttons and prints are smooth and the screen's
   pixels are sharp blocks; dragging the left stick while a note plays bends and sweeps
   it, and both sticks show on the plugin's screen.
5. same on the VM over `DISPLAY=:0`.

## Agents

Planning and review stay in the main session. Each phase's code is written by one
sub-agent briefed with this file, `decisions.md` and the phase's section, working on
`main` and committing as it goes; the main session reviews, builds and runs the checks
before the next phase starts. Phases run in order since each builds on the last.

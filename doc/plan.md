# Plan

Phases of the first build, with what each delivers and how it is checked. Each
phase ends with a build and the tests on the platforms it touches, then a commit (or a
few). Choices referenced as D1..D15 are in `decisions.md`.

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

From `tests/` and `tests/CMakeLists.txt`. The unit tests are two Catch2 binaries:
`deh_tests` links the host's and the plugin's code, `deh_host_tests` loads the built
`saw_filter.clap` the way the host does. ctest lists each of their cases on its own
(`unit: ...`, `host: ...`, through `catch_discover_tests`), with a 120 s timeout; the
runs of the binary have 30 s.

| test | kind | platforms |
|---|---|---|
| header compile + struct layout, in C and C++ (`header_test`, `header_check.c`) | unit | both |
| SPSC queue, byte queue and triple buffer (also across two threads), event list | unit | both |
| MIDI bytes and CoreMIDI UMP words to CLAP events | unit | both |
| argument parsing (`options_test`) | unit | both |
| key tables: mac and X11 keycodes by position, X11 keysyms | unit | both |
| poll main loop: timers, posted work, fds | unit | both |
| canvas primitives and font | unit (pixel probes) | both |
| plugin instance: timers, null functions, port caps, block splitting, MIDI frames, a session on a real audio thread | unit with fake plugins | both |
| saw filter: a held note sounds, a lower cutoff is darker, release, voice stealing, resonance below full scale, state, params, ParamSync across two threads, display and gui render (`saw_filter_test`) | unit on the plugin's code | both |
| saw filter's embedded side: routing, lights, rumble, pixels/2 damage (`saw_filter_embedded_test`) | unit with a fake host | both |
| device model: one id space, legal roles, parents, details | unit | both |
| embedded host: opt-in gate, routing, RESET/FOCUS replay, menu, outputs, displays, damage, suspend, clock | unit with a fake plugin | both |
| validate: a good plugin passes, misbehaviour is found | unit with fake plugins | both |
| presets: scan, cache (truncated or malformed files refused), tree, browser render | unit | both |
| handheld and remote controls views render and take input | unit (pixel probes) | both |
| clap gui view: teardown after the plugin's closed callback, the floating placeholder | unit with fakes | both |
| remote view, embedded host and handheld on the real saw_filter.clap (`deh_host_tests`) | unit, loads the bundle | both |
| JACK port picking | unit | Linux only |
| `--print` / `--validate` on saw_filter | integration (ctest runs the binary) | both |
| each view and `--all` on saw_filter, `--run-for 2` | integration, opens windows | both; skip without a display (the host exits 77) |
| `--list`, `--print`, `--validate`, `--print-presets`, `--presets`, `--embeddedgui` on an installed plugin (`DEH_TEST_PLUGIN`, Six Sines or Surge XT by default) | integration | both; skip when it is not installed, and the window ones without a display |
| windows open, gui embeds, keys play | manual checklist | both |

The offline render the plan first had as an integration test, a note sounds and a lower
cutoff is darker, is covered by the unit tests in `saw_filter_test.cpp` instead.

## Manual checklist

1. `--clapgui` with Six Sines (mac) shows its gui; resizing follows; MIDI plays.
2. `--all` with saw_filter: four windows; turning a knob in the plugin gui moves the
   remote control; the handheld screen shows the change; the preset browser says the
   plugin has no preset discovery factory.
3. handheld: arrows select params, face buttons play, MENU opens the overlay and takes
   the panel, Resume gives it back, Suspend device and F5 put it to sleep and wake it,
   START rumbles and the case shakes.
4. handheld: on a Retina screen the case, buttons and prints are smooth and the screen's
   pixels are sharp blocks; dragging the left stick while a note plays bends and sweeps
   it, and both sticks show on the plugin's screen.
5. `--presets` with a plugin which offers preset discovery: Scan finds its presets, a double
   click loads one, and loading one from the plugin's own browser moves the selection.
6. same on the VM over `DISPLAY=:0`.

## Agents

Planning and review stay in the main session. Each phase's code is written by one
sub-agent briefed with this file, `decisions.md` and the phase's section, working on
`main` and committing as it goes; the main session reviews, builds and runs the checks
before the next phase starts. Phases run in order since each builds on the last.

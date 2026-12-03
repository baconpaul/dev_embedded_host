# Notes on the header

Points in `clap.embedded-hardware/2`, as merged into free-audio/clap `next` (CLAP 1.2.11),
which were ambiguous or unsaid when writing the host side, and the reading
`dev_embedded_host` took. Candidates for discussion upstream. The first list was written
against the PR's `/1`; what `/2` settled is kept at the end.

## Still open in /2

1. **NO_ROLE.** The overview says "NO_ROLE is UINT32_MAX or 0", but 0 is `DPAD_UP` and
   the constant is `UINT32_MAX`. We use `UINT32_MAX` only.
2. **FOCUS 1 when a panel is given back.** A host which takes a panel's inputs for its
   menu sends a RESET when it gives them back, followed by their state, and FOCUS 1
   "when the plugin's outputs show again", but which comes first is unsaid. We send
   RESET, the state, then FOCUS 1.
3. **Which threads get RESET and FOCUS.** The event type comment says RESET goes "to
   every thread which gets any event of the panel, whatever the routing says", which
   reads two ways; the Focus section says process() and, for a plugin with the plugin
   side, process_main_thread(), "whatever the routing". We send both to both threads
   (main only for a plugin with the plugin side).
4. **`timestamp_ns` on replayed events,** and on `get_input_state` answers. "The time the
   hardware reported it" has no meaning for a replay. Replays on either thread carry
   their RESET's own timestamp, and a state answer the time of the call.
5. **PIXELS sizes.** `/2` says what `header.size` is, and that a host reads no colour
   past it, not whether a larger one is an error; we reject any mismatch. Hosts need
   64-bit maths for `first + count`, which we use; worth stating.
6. **`buffer_age` around UNCHANGED and FAILED.** Age counts presented frames, but the
   header doesn't say what the buffer holds after either. We keep the age after
   UNCHANGED (nothing was presented, the buffer should be untouched) and give 0 after
   FAILED (the plugin may have half drawn).
7. **Damage advice.** The header now says the host uploads only the listed rects, which
   is what we do, so a plugin that redraws more than it lists shows stale pixels here.
   It could still tell a plugin to list generously when unsure, or to list none for the
   whole canvas. A rect outside the canvas, or more rects than `damage_capacity`, we
   report and treat as the whole canvas.
8. **`hardware_changed` and RESET order on attach.** A RESET for an attached panel
   replays its state, which names element ids the plugin only learns by re-reading the
   lists in `hardware_changed`. The header should say `hardware_changed` comes first.
   Our handheld never changes, so we haven't had to choose.
9. **Outputs of a plugin without the plugin side.** It has no `output_routing`, so the
   rule that the host ignores outputs from unrouted threads would ignore all of them.
   We accept them from both threads. The host keeps driving an output until the
   plugin's first event to it, which takes it over.
10. **Inputs while suspended on the main thread.** `/2` drops audio-thread events while
    not processing; the main thread is unsaid. Nothing reaches process_main_thread()
    while suspended: main-thread events still pending at suspend are dropped, new ones
    are not queued, and a `request_process_main_thread` made while asleep is answered
    after resume. We keep tracking state and replay it at the RESET after resume.
11. **Smaller:**
    - `display_request_frame` for a display that isn't open: we warn.
    - `routing_changed` before delivery has started: we ignore it.
    - the encoder kind has no input role, so a plugin finds it by kind and PUSHABLE.
12. **Typos** in the overview: "the both the hardware", "zero or mode pieces",
    "A host on pedal", "a a plain CLAP", "implelement", "supressed",
    "tells the the host stops driving", "through one api. a surface" (lower case),
    "hosts with a display to support", "other apis mechanisms".

## Settled by /2

- **One id space** for devices, panels and elements, chosen by the host.
- **Rumble while unfocused** is never kept: "a rumble cut short by suspend, focus loss or
  destroy stays stopped". We drop it.
- **TEXT vs a claimed display:** one owner; while the plugin owns it the host ignores
  TEXT.
- **Preferred size** is gone: pixels/2 draws at the display's own size.
- **The MENU press** reaches the plugin: HOST_SHARED inputs "are still delivered".
- **`buffer_age` after a failed render** is covered as far as FAILED meaning "keep the
  previous frame" (see 6 for what the age should be).
- **Taking a panel's inputs for a menu:** a RESET when the host takes them and when it
  gives them back, then their state, and a RESET of a panel without focus is followed by
  FOCUS 0. So taking is RESET, FOCUS 0, which is what we send (see 2 for giving back).
- **FILL with `first != 0` and `count = UINT32_MAX`:** pixels beyond `pixel_count` are
  ignored, so it fills from `first` to the end, as we read it.
- **Damage reaching the screen:** the host uploads only the listed rects, as we do (see 7).
- **`get_element_detail` / `get_input_state` with too little room** return false. We
  also report it, since it is always a plugin bug.
- **The registry's `query` off the main thread:** `event-registry.h` marks it
  `[main-thread]`, so we refuse it elsewhere.

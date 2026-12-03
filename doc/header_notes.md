# Notes on the header

Points in `clap.embedded-hardware/2`, as merged into free-audio/clap `next` (CLAP 1.2.11),
which were ambiguous or unsaid when writing the host side, and the reading
`dev_embedded_host` took. Candidates for discussion upstream. The first list was written
against the PR's `/1`; what `/2` settled is kept at the end.

## Still open in /2

1. **NO_ROLE.** The overview says "NO_ROLE is UINT32_MAX or 0", but 0 is `DPAD_UP` and
   the constant is `UINT32_MAX`. We use `UINT32_MAX` only.
2. **Focus and input taking at once.** "A RESET of a panel without focus is followed by
   FOCUS 0" doesn't order things when a host menu both hides outputs and takes inputs.
   We send RESET, FOCUS 0 when taking the panel; RESET, replay, FOCUS 1 when giving it
   back.
3. **Which threads get RESET and FOCUS.** The event type comment says RESET goes "to
   every thread which gets any event of the panel"; the Focus section says process()
   and process_main_thread() "whatever the routing". We send both to both threads (main
   only for a plugin with the plugin side).
4. **`timestamp_ns` on replayed events,** and on `get_input_state` answers. "The time the
   hardware reported it" has no meaning for a replay. We use the RESET's time, and now
   for a state answer.
5. **PIXELS sizes.** `/2` says what `header.size` is, not whether a larger one is an
   error; we reject any mismatch. FILL with `first != 0` and `count = UINT32_MAX` we read
   as fill to the end. Hosts need 64-bit maths for `first + count`; worth stating.
6. **`buffer_age` around UNCHANGED and FAILED.** Age counts presented frames, but the
   header doesn't say what the buffer holds after either. We keep the age after
   UNCHANGED (nothing was presented, the buffer should be untouched) and give 0 after
   FAILED (the plugin may have half drawn).
7. **Damage and what reaches the screen.** We copy only the listed rects, so a plugin
   that redraws more than it lists shows stale pixels. That is what a bus-limited host
   does, but the header could say so, so a plugin knows to list generously.
8. **`hardware_changed` and RESET order on attach.** A RESET for an attached panel
   replays its state, which names element ids the plugin only learns by re-reading the
   lists in `hardware_changed`. The header should say `hardware_changed` comes first.
   Our handheld never changes, so we haven't had to choose.
9. **Outputs of a plugin without the plugin side.** It has no `output_routing`, so the
   rule that the host ignores outputs from unrouted threads would ignore all of them.
   We accept them from both threads.
10. **Inputs while suspended on the main thread.** `/2` drops audio-thread events while
    not processing; the main thread is unsaid. We track state, deliver nothing, and
    replay at the RESET after resume.
11. **Smaller:**
    - `display_request_frame` for a display that isn't open: we warn.
    - `routing_changed` before delivery has started: we ignore it.
    - the registry `query` off the main thread: we refuse it.
    - the encoder kind has no input role, so a plugin finds it by kind and PUSHABLE.
    - `get_element_detail` / `get_input_state` with too little room return false; we
      also report it, since it is always a plugin bug.
12. **Typos** in the overview: "the both the hardware", "zero or mode pieces",
    "a a plain CLAP", "implelement", "supressed", "tells the the host stops driving",
    "hosts with a display to support".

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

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

#ifndef DEH_CORE_MIDI_H
#define DEH_CORE_MIDI_H

#include <clap/clap.h>

#include <cstddef>
#include <cstdint>

namespace deh
{

// one short midi 1.0 message; frame is the offset in the block it lands in
struct MidiEvent
{
    uint32_t frame{0};
    uint8_t size{0};
    uint8_t data[3]{};
    // when it arrived on the backend's host clock; 0 puts it at the block start
    uint64_t hostTime{0};
};

// expected length of a channel voice message from its status byte, 0 if not one
size_t midiChannelMessageSize(uint8_t status);

// builds an event from raw bytes; false for sysex, realtime and malformed input
bool makeMidiEvent(const uint8_t *bytes, size_t len, uint32_t frame, MidiEvent &out);

// 32 bit words in a universal midi packet, from the message type in its first word
uint32_t umpWordCount(uint32_t firstWord);
// a midi 1.0 channel voice packet as an event, any group; false for every other packet
bool umpToMidiEvent(uint32_t firstWord, MidiEvent &out);

// each midi 1.0 channel voice message in a run of packets; a packet cut short ends the run
template <typename Fn> void forEachUmpMidiEvent(const uint32_t *words, uint32_t count, Fn &&fn)
{
    uint32_t w = 0;
    while (w < count) {
        uint32_t n = umpWordCount(words[w]);
        if (n > count - w)
            return;
        MidiEvent ev;
        if (umpToMidiEvent(words[w], ev))
            fn(ev);
        w += n;
    }
}

enum class NoteDialect
{
    None,
    Clap,
    Midi
};

// the plugin's preference if we speak it, else clap notes if supported, else raw midi
NoteDialect chooseNoteDialect(uint32_t supported, uint32_t preferred);

union ClapEventStorage
{
    clap_event_header_t header;
    clap_event_note_t note;
    clap_event_note_expression_t expression;
    clap_event_midi_t midi;
    clap_event_param_value_t param;
    clap_event_param_mod_t mod;
    clap_event_param_gesture_t gesture;
};

// at most one clap event, false if dropped; a port without midi gets pressure as an expression
bool midiToClap(const MidiEvent &m, uint16_t port, NoteDialect dialect, uint32_t supported,
                ClapEventStorage &out);

} // namespace deh

#endif // DEH_CORE_MIDI_H

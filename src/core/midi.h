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
};

// expected length of a channel voice message from its status byte, 0 if not one
size_t midiChannelMessageSize(uint8_t status);

// builds an event from raw bytes; false for sysex, realtime and malformed input
bool makeMidiEvent(const uint8_t *bytes, size_t len, uint32_t frame, MidiEvent &out);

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

// one midi message becomes at most one clap event; false when it is dropped
bool midiToClap(const MidiEvent &m, uint16_t port, NoteDialect dialect, ClapEventStorage &out);

} // namespace deh

#endif // DEH_CORE_MIDI_H

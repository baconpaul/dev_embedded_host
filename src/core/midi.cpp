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

#include "midi.h"

#include <cstring>

namespace deh
{

size_t midiChannelMessageSize(uint8_t status)
{
    switch (status & 0xF0) {
    case 0x80:
    case 0x90:
    case 0xA0:
    case 0xB0:
    case 0xE0:
        return 3;
    case 0xC0:
    case 0xD0:
        return 2;
    default:
        return 0;
    }
}

bool makeMidiEvent(const uint8_t *bytes, size_t len, uint32_t frame, MidiEvent &out)
{
    if (!bytes || len == 0)
        return false;
    auto need = midiChannelMessageSize(bytes[0]);
    if (need == 0 || len < need)
        return false;
    for (size_t i = 1; i < need; ++i)
        if (bytes[i] & 0x80)
            return false;
    out = {};
    out.frame = frame;
    out.size = (uint8_t)need;
    std::memcpy(out.data, bytes, need);
    return true;
}

uint32_t umpWordCount(uint32_t firstWord)
{
    static const uint8_t sizes[16] = {1, 1, 1, 2, 2, 4, 1, 1, 2, 2, 2, 3, 3, 4, 4, 4};
    return sizes[firstWord >> 28];
}

bool umpToMidiEvent(uint32_t firstWord, MidiEvent &out)
{
    if (firstWord >> 28 != 0x2)
        return false;
    uint8_t bytes[3] = {(uint8_t)(firstWord >> 16), (uint8_t)(firstWord >> 8), (uint8_t)firstWord};
    return makeMidiEvent(bytes, 3, 0, out);
}

NoteDialect chooseNoteDialect(uint32_t supported, uint32_t preferred)
{
    if (preferred == CLAP_NOTE_DIALECT_CLAP && (supported & CLAP_NOTE_DIALECT_CLAP))
        return NoteDialect::Clap;
    if (preferred == CLAP_NOTE_DIALECT_MIDI && (supported & CLAP_NOTE_DIALECT_MIDI))
        return NoteDialect::Midi;
    if (supported & CLAP_NOTE_DIALECT_CLAP)
        return NoteDialect::Clap;
    if (supported & CLAP_NOTE_DIALECT_MIDI)
        return NoteDialect::Midi;
    return NoteDialect::None;
}

bool midiToClap(const MidiEvent &m, uint16_t port, NoteDialect dialect, uint32_t supported,
                ClapEventStorage &out)
{
    if (dialect == NoteDialect::None || m.size == 0 || midiChannelMessageSize(m.data[0]) != m.size)
        return false;

    std::memset(&out, 0, sizeof(out));
    uint8_t kind = m.data[0] & 0xF0;
    uint8_t channel = m.data[0] & 0x0F;
    bool takesMidi = dialect == NoteDialect::Midi || (supported & CLAP_NOTE_DIALECT_MIDI);

    if (dialect == NoteDialect::Clap && (kind == 0x80 || kind == 0x90)) {
        bool on = kind == 0x90 && m.data[2] > 0;
        auto &n = out.note;
        n.header.size = sizeof(clap_event_note_t);
        n.header.time = m.frame;
        n.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        n.header.type = on ? CLAP_EVENT_NOTE_ON : CLAP_EVENT_NOTE_OFF;
        n.header.flags = CLAP_EVENT_IS_LIVE;
        n.note_id = -1;
        n.port_index = (int16_t)port;
        n.channel = (int16_t)channel;
        n.key = (int16_t)m.data[1];
        n.velocity = m.data[2] / 127.0;
        return true;
    }

    if (!takesMidi) {
        if (kind != 0xA0 && kind != 0xD0)
            return false;
        // channel pressure reaches every voice on the channel through the key wildcard
        bool poly = kind == 0xA0;
        auto &x = out.expression;
        x.header.size = sizeof(clap_event_note_expression_t);
        x.header.time = m.frame;
        x.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
        x.header.type = CLAP_EVENT_NOTE_EXPRESSION;
        x.header.flags = CLAP_EVENT_IS_LIVE;
        x.expression_id = CLAP_NOTE_EXPRESSION_PRESSURE;
        x.note_id = -1;
        x.port_index = (int16_t)port;
        x.channel = (int16_t)channel;
        x.key = poly ? (int16_t)m.data[1] : (int16_t)-1;
        x.value = (poly ? m.data[2] : m.data[1]) / 127.0;
        return true;
    }

    auto &e = out.midi;
    e.header.size = sizeof(clap_event_midi_t);
    e.header.time = m.frame;
    e.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
    e.header.type = CLAP_EVENT_MIDI;
    e.header.flags = CLAP_EVENT_IS_LIVE;
    e.port_index = port;
    std::memcpy(e.data, m.data, m.size);
    return true;
}

} // namespace deh

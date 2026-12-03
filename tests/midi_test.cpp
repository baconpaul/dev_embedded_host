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

#include "core/midi.h"
#include "core/midi_input.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstring>
#include <iterator>
#include <vector>

using namespace deh;
using Catch::Matchers::WithinAbs;

namespace
{
constexpr uint32_t kClapAndMidi = CLAP_NOTE_DIALECT_CLAP | CLAP_NOTE_DIALECT_MIDI;

MidiEvent ev(uint8_t a, uint8_t b, uint8_t c, uint32_t frame = 0)
{
    uint8_t bytes[3] = {a, b, c};
    MidiEvent e;
    REQUIRE(makeMidiEvent(bytes, 3, frame, e));
    return e;
}
} // namespace

TEST_CASE("makeMidiEvent sizes channel messages and rejects the rest")
{
    MidiEvent e;
    uint8_t pc[] = {0xC3, 0x10};
    REQUIRE(makeMidiEvent(pc, 2, 7, e));
    REQUIRE(e.size == 2);
    REQUIRE(e.frame == 7);

    uint8_t shortNote[] = {0x90, 60};
    REQUIRE_FALSE(makeMidiEvent(shortNote, 2, 0, e));
    uint8_t clock[] = {0xF8};
    REQUIRE_FALSE(makeMidiEvent(clock, 1, 0, e));
    uint8_t sysex[] = {0xF0, 0x7E, 0xF7};
    REQUIRE_FALSE(makeMidiEvent(sysex, 3, 0, e));
    uint8_t badData[] = {0x90, 0x80, 0x10};
    REQUIRE_FALSE(makeMidiEvent(badData, 3, 0, e));
    uint8_t running[] = {60, 100, 0};
    REQUIRE_FALSE(makeMidiEvent(running, 3, 0, e));
}

TEST_CASE("ump word counts follow the message type")
{
    const uint32_t expected[16] = {1, 1, 1, 2, 2, 4, 1, 1, 2, 2, 2, 3, 3, 4, 4, 4};
    for (uint32_t mt = 0; mt < 16; ++mt) {
        CAPTURE(mt);
        CHECK(umpWordCount(mt << 28) == expected[mt]);
        CHECK(umpWordCount((mt << 28) | 0x0FFFFFFF) == expected[mt]);
    }
}

TEST_CASE("ump midi 1.0 channel voice packets become events, in any group")
{
    MidiEvent e;
    REQUIRE(umpToMidiEvent(0x20903C64, e));
    CHECK(e.size == 3);
    CHECK(e.data[0] == 0x90);
    CHECK(e.data[1] == 0x3C);
    CHECK(e.data[2] == 0x64);
    CHECK(e.frame == 0);
    CHECK(e.hostTime == 0);
    REQUIRE(umpToMidiEvent(0x2FC51000, e));
    CHECK(e.size == 2);
    CHECK(e.data[0] == 0xC5);
    CHECK(e.data[1] == 0x10);
    // a data byte with its top bit set is malformed
    CHECK_FALSE(umpToMidiEvent(0x20908064, e));
    // system realtime, utility and midi 2.0 are not midi 1.0 channel voice
    CHECK_FALSE(umpToMidiEvent(0x10F80000, e));
    CHECK_FALSE(umpToMidiEvent(0x00100000, e));
    CHECK_FALSE(umpToMidiEvent(0x40903C00, e));
}

TEST_CASE("a ump stream passes only its midi 1.0 channel voice messages")
{
    const uint32_t words[] = {
        0x00200010,                                     // utility: jr timestamp
        0x10F80000,                                     // system: clock
        0x30167E7F, 0x0D700000,                         // sysex7, two words
        0x20903C64,                                     // note on
        0x40903C00, 0xFFFF0000,                         // midi 2.0 note on, skipped
        0x50010203, 0x04050607, 0x08090A0B, 0x0C0D0E0F, // data128, four words
        0xD0000000, 0x20B00740, 0,          0,          // flex data whose words look like a cc
        0x22B00740,                                     // cc, group 2
        0xF0000000, 0,          0,          0,          // stream
        0x20803C00,                                     // note off
    };
    std::vector<MidiEvent> got;
    forEachUmpMidiEvent(words, (uint32_t)std::size(words), [&](MidiEvent &e) { got.push_back(e); });
    REQUIRE(got.size() == 3);
    CHECK(got[0].data[0] == 0x90);
    CHECK(got[1].data[0] == 0xB0);
    CHECK(got[1].data[1] == 0x07);
    CHECK(got[1].data[2] == 0x40);
    CHECK(got[2].data[0] == 0x80);

    // a packet cut short at the end is dropped
    got.clear();
    const uint32_t cut[] = {0x20903C64, 0x40903C00};
    forEachUmpMidiEvent(cut, 2, [&](MidiEvent &e) { got.push_back(e); });
    CHECK(got.size() == 1);
    got.clear();
    forEachUmpMidiEvent(words, 0, [&](MidiEvent &e) { got.push_back(e); });
    CHECK(got.empty());
}

TEST_CASE("note on becomes a clap note on in the clap dialect")
{
    ClapEventStorage out;
    REQUIRE(midiToClap(ev(0x92, 64, 127, 5), 0, NoteDialect::Clap, kClapAndMidi, out));
    REQUIRE(out.header.type == CLAP_EVENT_NOTE_ON);
    REQUIRE(out.header.space_id == CLAP_CORE_EVENT_SPACE_ID);
    REQUIRE(out.header.size == sizeof(clap_event_note_t));
    REQUIRE(out.header.time == 5);
    REQUIRE(out.note.channel == 2);
    REQUIRE(out.note.key == 64);
    REQUIRE(out.note.note_id == -1);
    REQUIRE(out.note.port_index == 0);
    REQUIRE_THAT(out.note.velocity, WithinAbs(1.0, 1e-9));
}

TEST_CASE("note off and velocity zero note on both become clap note off")
{
    ClapEventStorage out;
    REQUIRE(midiToClap(ev(0x80, 60, 64), 1, NoteDialect::Clap, kClapAndMidi, out));
    REQUIRE(out.header.type == CLAP_EVENT_NOTE_OFF);
    REQUIRE(out.note.key == 60);
    REQUIRE(out.note.port_index == 1);
    REQUIRE_THAT(out.note.velocity, WithinAbs(64.0 / 127.0, 1e-9));

    REQUIRE(midiToClap(ev(0x9F, 61, 0), 0, NoteDialect::Clap, kClapAndMidi, out));
    REQUIRE(out.header.type == CLAP_EVENT_NOTE_OFF);
    REQUIRE(out.note.channel == 15);
    REQUIRE(out.note.key == 61);
    REQUIRE_THAT(out.note.velocity, WithinAbs(0.0, 1e-9));
}

TEST_CASE("cc, pitch bend and pressure pass through as midi in the clap dialect")
{
    ClapEventStorage out;
    REQUIRE(midiToClap(ev(0xB0, 1, 99), 0, NoteDialect::Clap, kClapAndMidi, out));
    REQUIRE(out.header.type == CLAP_EVENT_MIDI);
    REQUIRE(out.header.size == sizeof(clap_event_midi_t));
    REQUIRE(out.midi.data[0] == 0xB0);
    REQUIRE(out.midi.data[1] == 1);
    REQUIRE(out.midi.data[2] == 99);

    REQUIRE(midiToClap(ev(0xE1, 0, 64), 0, NoteDialect::Clap, kClapAndMidi, out));
    REQUIRE(out.header.type == CLAP_EVENT_MIDI);
    REQUIRE(out.midi.data[0] == 0xE1);

    uint8_t pressure[] = {0xD0, 33};
    MidiEvent p;
    REQUIRE(makeMidiEvent(pressure, 2, 0, p));
    REQUIRE(midiToClap(p, 0, NoteDialect::Clap, kClapAndMidi, out));
    REQUIRE(out.header.type == CLAP_EVENT_MIDI);
    REQUIRE(out.midi.data[1] == 33);
    REQUIRE(out.midi.data[2] == 0);
}

TEST_CASE("a clap only port gets pressure as note expressions and nothing else that is midi")
{
    ClapEventStorage out;
    REQUIRE(midiToClap(ev(0x93, 60, 100), 0, NoteDialect::Clap, CLAP_NOTE_DIALECT_CLAP, out));
    REQUIRE(out.header.type == CLAP_EVENT_NOTE_ON);

    REQUIRE(midiToClap(ev(0xA3, 60, 127, 4), 1, NoteDialect::Clap, CLAP_NOTE_DIALECT_CLAP, out));
    REQUIRE(out.header.type == CLAP_EVENT_NOTE_EXPRESSION);
    REQUIRE(out.header.size == sizeof(clap_event_note_expression_t));
    REQUIRE(out.header.time == 4);
    REQUIRE(out.expression.expression_id == CLAP_NOTE_EXPRESSION_PRESSURE);
    REQUIRE(out.expression.port_index == 1);
    REQUIRE(out.expression.channel == 3);
    REQUIRE(out.expression.key == 60);
    REQUIRE(out.expression.note_id == -1);
    REQUIRE_THAT(out.expression.value, WithinAbs(1.0, 1e-9));

    uint8_t pressure[] = {0xD2, 0};
    MidiEvent p;
    REQUIRE(makeMidiEvent(pressure, 2, 0, p));
    REQUIRE(midiToClap(p, 0, NoteDialect::Clap, CLAP_NOTE_DIALECT_CLAP, out));
    REQUIRE(out.header.type == CLAP_EVENT_NOTE_EXPRESSION);
    REQUIRE(out.expression.channel == 2);
    REQUIRE(out.expression.key == -1);
    REQUIRE_THAT(out.expression.value, WithinAbs(0.0, 1e-9));

    REQUIRE_FALSE(midiToClap(ev(0xB0, 1, 99), 0, NoteDialect::Clap, CLAP_NOTE_DIALECT_CLAP, out));
    REQUIRE_FALSE(midiToClap(ev(0xE0, 0, 64), 0, NoteDialect::Clap, CLAP_NOTE_DIALECT_CLAP, out));
    uint8_t program[] = {0xC0, 5};
    REQUIRE(makeMidiEvent(program, 2, 0, p));
    REQUIRE_FALSE(midiToClap(p, 0, NoteDialect::Clap, CLAP_NOTE_DIALECT_CLAP, out));
}

TEST_CASE("the midi dialect passes notes through untouched")
{
    ClapEventStorage out;
    REQUIRE(midiToClap(ev(0x90, 60, 0), 2, NoteDialect::Midi, CLAP_NOTE_DIALECT_MIDI, out));
    REQUIRE(out.header.type == CLAP_EVENT_MIDI);
    REQUIRE(out.midi.port_index == 2);
    REQUIRE(out.midi.data[0] == 0x90);
    REQUIRE(out.midi.data[2] == 0);

    REQUIRE(midiToClap(ev(0x80, 60, 10), 0, NoteDialect::Midi, CLAP_NOTE_DIALECT_MIDI, out));
    REQUIRE(out.header.type == CLAP_EVENT_MIDI);
}

TEST_CASE("no note port drops everything")
{
    ClapEventStorage out;
    REQUIRE_FALSE(midiToClap(ev(0x90, 60, 100), 0, NoteDialect::None, 0, out));
    REQUIRE_FALSE(midiToClap(ev(0xB0, 1, 1), 0, NoteDialect::None, 0, out));
}

TEST_CASE("dialect choice follows the plugin's preference, then clap, then midi")
{
    const uint32_t clap = CLAP_NOTE_DIALECT_CLAP, midi = CLAP_NOTE_DIALECT_MIDI,
                   mpe = CLAP_NOTE_DIALECT_MIDI_MPE, midi2 = CLAP_NOTE_DIALECT_MIDI2;
    REQUIRE(chooseNoteDialect(clap | midi, clap) == NoteDialect::Clap);
    REQUIRE(chooseNoteDialect(clap | midi, midi) == NoteDialect::Midi);
    REQUIRE(chooseNoteDialect(clap | midi, midi2) == NoteDialect::Clap);
    REQUIRE(chooseNoteDialect(clap, 0) == NoteDialect::Clap);
    REQUIRE(chooseNoteDialect(midi, midi) == NoteDialect::Midi);
    REQUIRE(chooseNoteDialect(midi | mpe, mpe) == NoteDialect::Midi);
    REQUIRE(chooseNoteDialect(midi2, midi2) == NoteDialect::None);
    REQUIRE(chooseNoteDialect(0, 0) == NoteDialect::None);
    // a preference the plugin does not list is ignored
    REQUIRE(chooseNoteDialect(midi, clap) == NoteDialect::Midi);
}

TEST_CASE("midi selection parses all, none, index and name")
{
    auto all = MidiSelection::parse("");
    REQUIRE(all.mode == MidiSelection::Mode::All);
    REQUIRE(all.matches(3, "anything"));
    REQUIRE(MidiSelection::parse("all").mode == MidiSelection::Mode::All);

    auto none = MidiSelection::parse("none");
    REQUIRE(none.mode == MidiSelection::Mode::None);
    REQUIRE_FALSE(none.matches(0, "x"));

    auto idx = MidiSelection::parse("2");
    REQUIRE(idx.mode == MidiSelection::Mode::Index);
    REQUIRE(idx.matches(2, "x"));
    REQUIRE_FALSE(idx.matches(1, "x"));

    auto name = MidiSelection::parse("keystation");
    REQUIRE(name.mode == MidiSelection::Mode::Name);
    REQUIRE(name.matches(0, "M-Audio Keystation 49"));
    REQUIRE_FALSE(name.matches(0, "IAC Bus 1"));
}

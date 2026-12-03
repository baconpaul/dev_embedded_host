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

#include "platform/linux/jack_ports.h"

#include <catch2/catch_test_macros.hpp>

using namespace deh;

namespace
{
std::vector<JackPortNames> sources()
{
    return {{"Midi-Bridge:Midi Through Port-0 (capture)", {"alsa_pcm:Midi-Through/midi_capture_1"}},
            {"Midi-Bridge:Arturia KeyStep 37:(capture_0) KeyStep", {"alsa_pcm:KeyStep/capture"}},
            {"bluez_midi.server:out", {}}};
}
} // namespace

TEST_CASE("jack midi selection picks all, none and by index")
{
    REQUIRE(selectJackMidiSources(MidiSelection::parse(""), sources()) ==
            std::vector<size_t>{0, 1, 2});
    REQUIRE(selectJackMidiSources(MidiSelection::parse("none"), sources()).empty());
    REQUIRE(selectJackMidiSources(MidiSelection::parse("1"), sources()) == std::vector<size_t>{1});
    REQUIRE(selectJackMidiSources(MidiSelection::parse("7"), sources()).empty());
}

TEST_CASE("jack midi selection matches a name substring in the port name or an alias")
{
    REQUIRE(selectJackMidiSources(MidiSelection::parse("keystep"), sources()) ==
            std::vector<size_t>{1});
    REQUIRE(selectJackMidiSources(MidiSelection::parse("Midi-Through/"), sources()) ==
            std::vector<size_t>{0});
    REQUIRE(selectJackMidiSources(MidiSelection::parse("Midi-Bridge"), sources()) ==
            std::vector<size_t>{0, 1});
    REQUIRE(selectJackMidiSources(MidiSelection::parse("nothing like it"), sources()).empty());
}

TEST_CASE("jack playback ports pair outputs with physical ports")
{
    std::vector<std::string> two{"system:playback_1", "system:playback_2", "system:playback_3"};
    REQUIRE(pickPlaybackPorts(two, 2) ==
            std::vector<std::string>{"system:playback_1", "system:playback_2"});
    REQUIRE(pickPlaybackPorts({"mono:out"}, 2) == std::vector<std::string>{"mono:out", "mono:out"});
    REQUIRE(pickPlaybackPorts({}, 2).empty());
}

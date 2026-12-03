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

#include "midi_input.h"
#include "util.h"

#include <algorithm>
#include <cctype>

namespace deh
{

MidiSelection MidiSelection::parse(const std::string &s)
{
    MidiSelection r;
    if (s.empty() || s == "all")
        return r;
    if (s == "none") {
        r.mode = Mode::None;
        return r;
    }
    if (std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); })) {
        r.mode = Mode::Index;
        r.index = std::stoul(s);
        return r;
    }
    r.mode = Mode::Name;
    r.name = s;
    return r;
}

bool MidiSelection::matches(size_t sourceIndex, const std::string &sourceName) const
{
    switch (mode) {
    case Mode::All:
        return true;
    case Mode::None:
        return false;
    case Mode::Index:
        return sourceIndex == index;
    case Mode::Name:
        return lower(sourceName).find(lower(name)) != std::string::npos;
    }
    return false;
}

} // namespace deh

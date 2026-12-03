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

#ifndef DEH_CORE_MIDI_INPUT_H
#define DEH_CORE_MIDI_INPUT_H

#include "midi.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace deh
{

// which input ports to open: all, none, one by index, or those whose name contains a string
struct MidiSelection
{
    enum class Mode
    {
        All,
        None,
        Index,
        Name
    };
    Mode mode{Mode::All};
    size_t index{0};
    std::string name;

    static MidiSelection parse(const std::string &s);
    bool matches(size_t sourceIndex, const std::string &sourceName) const;
};

class MidiInput
{
  public:
    // called on the backend's midi thread; must not block
    using Callback = std::function<void(const MidiEvent &)>;

    virtual ~MidiInput() = default;

    virtual std::vector<std::string> sources() = 0;
    // opens the selected sources; opened gets the names actually connected
    virtual bool open(const MidiSelection &selection, Callback callback,
                      std::vector<std::string> &opened, std::string &err) = 0;
    virtual void close() = 0;
    virtual const char *name() const = 0;
};

} // namespace deh

#endif // DEH_CORE_MIDI_INPUT_H

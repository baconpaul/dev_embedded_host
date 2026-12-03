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

#ifndef DEH_CORE_AUDIO_BACKEND_H
#define DEH_CORE_AUDIO_BACKEND_H

#include "midi.h"
#include "midi_input.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace deh
{

// what the user asked for; a backend whose server owns the clock may ignore both
struct AudioRequest
{
    double sampleRate{48000.0};
    uint32_t blockSize{256};
    // for backends which deliver midi themselves
    MidiSelection midi;
};

// what the backend actually runs at; the plugin is activated with these
struct AudioConfig
{
    double sampleRate{0};
    uint32_t maxFrames{0};
    uint32_t outputChannels{2};
    std::string device;
    // midi sources a midi delivering backend saw, and the ones it connected
    std::vector<std::string> midiSources;
    std::vector<std::string> midiOpened;
};

// one callback's worth: outputs to fill and any midi the backend received this cycle
struct AudioBlock
{
    float *const *outputs{nullptr};
    uint32_t outputChannels{0};
    uint32_t frames{0};
    const MidiEvent *midi{nullptr};
    uint32_t midiCount{0};
    // queued midi with a host time lands at (hostTime - midiHostTime) * framesPerHostTick
    uint64_t midiHostTime{0};
    double framesPerHostTick{0};
};

class AudioBackend
{
  public:
    using Render = std::function<void(const AudioBlock &)>;

    virtual ~AudioBackend() = default;

    // opens the device and reports the real rate and largest block; no callbacks yet
    virtual bool open(const AudioRequest &request, AudioConfig &actual, std::string &err) = 0;
    virtual bool start(Render render, std::string &err) = 0;
    // after stop returns no render call is running or will run
    virtual void stop() = 0;
    virtual void close() = 0;
    virtual const char *name() const = 0;
    // true when midi arrives in AudioBlock rather than through a MidiInput
    virtual bool deliversMidi() const { return false; }
    // [main] polled; true when the server changed rate or block size, with the new config
    virtual bool configChanged(AudioConfig &actual) { return false; }
    // [main] polled; true once the device or server is gone for good
    virtual bool lost(std::string &why) { return false; }
    // [main] polled; true when output moved to another device with the same config
    virtual bool deviceChanged(std::string &device) { return false; }
};

// a real-time paced thread with no sound device
std::unique_ptr<AudioBackend> makeNullAudioBackend();

} // namespace deh

#endif // DEH_CORE_AUDIO_BACKEND_H

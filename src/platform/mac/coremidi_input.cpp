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

#include "mac_platform.h"

#include <CoreMIDI/CoreMIDI.h>
#include <mach/mach_time.h>

#include <atomic>
#include <thread>

namespace deh
{
namespace
{

std::string endpointName(MIDIEndpointRef e)
{
    CFStringRef s = nullptr;
    if (MIDIObjectGetStringProperty(e, kMIDIPropertyDisplayName, &s) != noErr || !s)
        if (MIDIObjectGetStringProperty(e, kMIDIPropertyName, &s) != noErr || !s)
            return "(unnamed)";
    char buf[256];
    std::string r = CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8) ? buf : "?";
    CFRelease(s);
    return r;
}

class CoreMidiInput : public MidiInput
{
  public:
    ~CoreMidiInput() override { close(); }

    std::vector<std::string> sources() override
    {
        std::vector<std::string> r;
        ItemCount n = MIDIGetNumberOfSources();
        for (ItemCount i = 0; i < n; ++i)
            r.push_back(endpointName(MIDIGetSource(i)));
        return r;
    }

    bool open(const MidiSelection &selection, Callback callback, std::vector<std::string> &opened,
              std::string &err) override
    {
        close();
        closing_ = false;
        callback_ = std::move(callback);
        if (MIDIClientCreateWithBlock(CFSTR("dev_embedded_host"), &client_, nullptr) != noErr) {
            err = "MIDIClientCreate failed";
            client_ = 0;
            return false;
        }
        auto status = MIDIInputPortCreateWithProtocol(client_, CFSTR("dev_embedded_host in"),
                                                      kMIDIProtocol_1_0, &port_,
                                                      ^(const MIDIEventList *list, void *) {
                                                        receive(list);
                                                      });
        if (status != noErr) {
            err = "MIDIInputPortCreate failed";
            close();
            return false;
        }
        ItemCount n = MIDIGetNumberOfSources();
        for (ItemCount i = 0; i < n; ++i) {
            auto src = MIDIGetSource(i);
            auto name = endpointName(src);
            if (!selection.matches(i, name))
                continue;
            if (MIDIPortConnectSource(port_, src, nullptr) == noErr) {
                opened.push_back(name);
                connected_.push_back(src);
            }
        }
        return true;
    }

    void close() override
    {
        // the input block holds this object, so quiesce it before anything goes away
        for (auto src : connected_)
            MIDIPortDisconnectSource(port_, src);
        connected_.clear();
        closing_ = true;
        while (receiving_.load() > 0)
            std::this_thread::yield();
        if (port_)
            MIDIPortDispose(port_);
        if (client_)
            MIDIClientDispose(client_);
        port_ = 0;
        client_ = 0;
    }

    const char *name() const override { return "coremidi"; }

  private:
    void receive(const MIDIEventList *list)
    {
        ++receiving_;
        if (!closing_)
            deliver(list);
        --receiving_;
    }

    void deliver(const MIDIEventList *list)
    {
        const MIDIEventPacket *p = &list->packet[0];
        for (UInt32 i = 0; i < list->numPackets; ++i) {
            // a zero time stamp means now
            uint64_t when = p->timeStamp ? p->timeStamp : mach_absolute_time();
            // system and sysex are not passed on
            forEachUmpMidiEvent(p->words, p->wordCount, [&](MidiEvent &ev) {
                if (callback_) {
                    ev.hostTime = when;
                    callback_(ev);
                }
            });
            p = MIDIEventPacketNext(p);
        }
    }

    MIDIClientRef client_{0};
    MIDIPortRef port_{0};
    Callback callback_;
    std::vector<MIDIEndpointRef> connected_;
    std::atomic<bool> closing_{false};
    std::atomic<int> receiving_{0};
};

} // namespace

std::unique_ptr<MidiInput> makeCoreMidiInput()
{
    return std::make_unique<CoreMidiInput>();
}

} // namespace deh

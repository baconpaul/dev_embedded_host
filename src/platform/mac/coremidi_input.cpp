#include "mac_platform.h"

#include <CoreMIDI/CoreMIDI.h>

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

// words per universal midi packet, by message type
uint32_t umpWords(uint32_t mt)
{
    static const uint8_t sizes[16] = {1, 1, 1, 2, 2, 4, 1, 1, 2, 2, 2, 3, 3, 4, 4, 4};
    return sizes[mt & 0xF];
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
            if (MIDIPortConnectSource(port_, src, nullptr) == noErr)
                opened.push_back(name);
        }
        return true;
    }

    void close() override
    {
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
        const MIDIEventPacket *p = &list->packet[0];
        for (UInt32 i = 0; i < list->numPackets; ++i) {
            uint32_t w = 0;
            while (w < p->wordCount) {
                uint32_t word = p->words[w];
                uint32_t mt = word >> 28;
                // midi 1.0 channel voice; system and sysex are not passed on
                if (mt == 0x2) {
                    uint8_t bytes[3] = {(uint8_t)(word >> 16), (uint8_t)(word >> 8), (uint8_t)word};
                    MidiEvent ev;
                    if (makeMidiEvent(bytes, 3, 0, ev) && callback_)
                        callback_(ev);
                }
                w += umpWords(mt);
            }
            p = MIDIEventPacketNext(p);
        }
    }

    MIDIClientRef client_{0};
    MIDIPortRef port_{0};
    Callback callback_;
};

} // namespace

std::unique_ptr<MidiInput> makeCoreMidiInput()
{
    return std::make_unique<CoreMidiInput>();
}

} // namespace deh

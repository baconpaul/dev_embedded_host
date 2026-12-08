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

#include "win32_platform.h"

#include "win32_util.h"

#include <mmsystem.h>

#include <atomic>
#include <cstdio>
#include <thread>

namespace deh
{
namespace
{

class WinMmMidiInput : public MidiInput
{
  public:
    ~WinMmMidiInput() override { close(); }

    std::vector<std::string> sources() override
    {
        std::vector<std::string> r;
        UINT n = midiInGetNumDevs();
        for (UINT i = 0; i < n; ++i) {
            MIDIINCAPSW caps{};
            if (midiInGetDevCapsW(i, &caps, sizeof(caps)) == MMSYSERR_NOERROR)
                r.push_back(win32::narrow(caps.szPname));
            else
                r.push_back("(unnamed)");
        }
        return r;
    }

    bool open(const MidiSelection &selection, Callback callback, std::vector<std::string> &opened,
              std::string &err) override
    {
        close();
        closing_ = false;
        callback_ = std::move(callback);
        auto names = sources();
        for (UINT i = 0; i < (UINT)names.size(); ++i) {
            if (!selection.matches(i, names[i]))
                continue;
            HMIDIIN h = nullptr;
            if (midiInOpen(&h, i, (DWORD_PTR)&WinMmMidiInput::onMidi, (DWORD_PTR)this,
                           CALLBACK_FUNCTION) != MMSYSERR_NOERROR) {
                // most often another program has it; winmm inputs are not shared
                std::fprintf(stderr, "[host] could not open midi input %s, is it in use?\n",
                             names[i].c_str());
                continue;
            }
            if (midiInStart(h) != MMSYSERR_NOERROR) {
                midiInClose(h);
                continue;
            }
            handles_.push_back(h);
            opened.push_back(names[i]);
        }
        return true;
    }

    void close() override
    {
        closing_ = true;
        for (auto h : handles_) {
            midiInStop(h);
            midiInReset(h);
            midiInClose(h);
        }
        handles_.clear();
        while (receiving_.load() > 0)
            std::this_thread::yield();
    }

    const char *name() const override { return "winmm"; }

  private:
    // on a winmm thread, which may differ between inputs
    static void CALLBACK onMidi(HMIDIIN, UINT msg, DWORD_PTR instance, DWORD_PTR param1,
                                DWORD_PTR)
    {
        if (msg != MIM_DATA)
            return;
        auto *self = reinterpret_cast<WinMmMidiInput *>(instance);
        ++self->receiving_;
        if (!self->closing_)
            self->deliver((uint32_t)param1);
        --self->receiving_;
    }

    void deliver(uint32_t packed)
    {
        uint8_t bytes[3] = {(uint8_t)(packed & 0xff), (uint8_t)((packed >> 8) & 0xff),
                            (uint8_t)((packed >> 16) & 0xff)};
        // system and realtime messages are not passed on
        size_t len = midiChannelMessageSize(bytes[0]);
        MidiEvent ev;
        if (!len || !makeMidiEvent(bytes, len, 0, ev))
            return;
        ev.hostTime = win32::qpcNow();
        // the callback feeds a single producer queue, and each input may call from its own thread
        while (busy_.test_and_set(std::memory_order_acquire))
            std::this_thread::yield();
        if (callback_)
            callback_(ev);
        busy_.clear(std::memory_order_release);
    }

    Callback callback_;
    std::vector<HMIDIIN> handles_;
    std::atomic<bool> closing_{false};
    std::atomic<int> receiving_{0};
    std::atomic_flag busy_ = ATOMIC_FLAG_INIT;
};

} // namespace

std::unique_ptr<MidiInput> makeWinMmMidiInput()
{
    return std::make_unique<WinMmMidiInput>();
}

} // namespace deh

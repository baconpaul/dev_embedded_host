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

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <mach/mach_time.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>

namespace deh
{
namespace
{

std::string cfString(CFStringRef s)
{
    if (!s)
        return {};
    char buf[512];
    if (!CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingUTF8))
        return {};
    return buf;
}

const AudioObjectPropertyAddress kDefaultOutputAddr{kAudioHardwarePropertyDefaultOutputDevice,
                                                    kAudioObjectPropertyScopeGlobal,
                                                    kAudioObjectPropertyElementMain};
const AudioObjectPropertyAddress kAliveAddr{kAudioDevicePropertyDeviceIsAlive,
                                            kAudioObjectPropertyScopeGlobal,
                                            kAudioObjectPropertyElementMain};

AudioDeviceID defaultOutputDevice()
{
    AudioDeviceID device = kAudioObjectUnknown;
    UInt32 size = sizeof(device);
    if (AudioObjectGetPropertyData(kAudioObjectSystemObject, &kDefaultOutputAddr, 0, nullptr, &size,
                                   &device) != noErr)
        return kAudioObjectUnknown;
    return device;
}

double deviceRate(AudioDeviceID device)
{
    AudioObjectPropertyAddress rateAddr{kAudioDevicePropertyNominalSampleRate,
                                        kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain};
    double rate = 0;
    UInt32 size = sizeof(rate);
    AudioObjectGetPropertyData(device, &rateAddr, 0, nullptr, &size, &rate);
    return rate;
}

bool alive(AudioDeviceID device)
{
    UInt32 isAlive = 1, size = sizeof(isAlive);
    AudioObjectGetPropertyData(device, &kAliveAddr, 0, nullptr, &size, &isAlive);
    return isAlive != 0;
}

// its name, and the rate conversion the unit does to reach it
std::string describeDevice(AudioDeviceID device, double sampleRate)
{
    AudioObjectPropertyAddress nameAddr{kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal,
                                        kAudioObjectPropertyElementMain};
    CFStringRef name = nullptr;
    UInt32 size = sizeof(name);
    std::string r = "default output";
    if (AudioObjectGetPropertyData(device, &nameAddr, 0, nullptr, &size, &name) == noErr && name) {
        r = cfString(name);
        CFRelease(name);
    }
    double rate = deviceRate(device);
    if (rate > 0 && rate != sampleRate)
        r += " (device at " + std::to_string((int)rate) + " Hz, converted)";
    return r;
}

class CoreAudioBackend : public AudioBackend
{
  public:
    ~CoreAudioBackend() override { close(); }

    bool open(const AudioRequest &request, AudioConfig &actual, std::string &err) override
    {
        close();
        AudioComponentDescription desc{kAudioUnitType_Output, kAudioUnitSubType_DefaultOutput,
                                       kAudioUnitManufacturer_Apple, 0, 0};
        AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
        if (!comp || AudioComponentInstanceNew(comp, &unit_) != noErr) {
            err = "no default output audio unit";
            unit_ = nullptr;
            return false;
        }

        AudioDeviceID device = 0;
        UInt32 size = sizeof(device);
        std::string deviceName = "default output";
        if (AudioUnitGetProperty(unit_, kAudioOutputUnitProperty_CurrentDevice,
                                 kAudioUnitScope_Global, 0, &device, &size) == noErr &&
            device) {
            deviceName = describeDevice(device, request.sampleRate);
            AudioObjectPropertyAddress bufAddr{kAudioDevicePropertyBufferFrameSize,
                                               kAudioObjectPropertyScopeGlobal,
                                               kAudioObjectPropertyElementMain};
            UInt32 frames = request.blockSize;
            if (AudioObjectSetPropertyData(device, &bufAddr, 0, nullptr, sizeof(frames), &frames) !=
                noErr)
                std::fprintf(stderr, "[host] could not set the device buffer to %u frames\n",
                             frames);
        }

        // the unit converts to the device rate, so the requested rate is the one we run at
        AudioStreamBasicDescription fmt{};
        fmt.mSampleRate = request.sampleRate;
        fmt.mFormatID = kAudioFormatLinearPCM;
        fmt.mFormatFlags =
            kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagIsNonInterleaved;
        fmt.mBytesPerPacket = 4;
        fmt.mFramesPerPacket = 1;
        fmt.mBytesPerFrame = 4;
        fmt.mChannelsPerFrame = 2;
        fmt.mBitsPerChannel = 32;
        AURenderCallbackStruct cb{&CoreAudioBackend::callback, this};
        if (AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0,
                                 &fmt, sizeof(fmt)) != noErr ||
            AudioUnitSetProperty(unit_, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input,
                                 0, &cb, sizeof(cb)) != noErr ||
            AudioUnitInitialize(unit_) != noErr) {
            err = "could not configure the output unit";
            AudioComponentInstanceDispose(unit_);
            unit_ = nullptr;
            return false;
        }

        config_.sampleRate = request.sampleRate;
        // the plugin never sees more than this; larger callbacks are split
        config_.maxFrames = request.blockSize;
        config_.outputChannels = 2;
        config_.device = deviceName;
        actual = config_;

        mach_timebase_info_data_t tb{};
        mach_timebase_info(&tb);
        framesPerTick_ = request.sampleRate * tb.numer / tb.denom / 1e9;
        device_ = device;
        deviceMoved_ = false;
        lost_ = changed_ = false;
        watch(true);
        return true;
    }

    bool start(Render render, std::string &err) override
    {
        if (!unit_) {
            err = "not open";
            return false;
        }
        render_ = std::move(render);
        if (AudioOutputUnitStart(unit_) != noErr) {
            err = "AudioOutputUnitStart failed";
            return false;
        }
        running_ = true;
        return true;
    }

    void stop() override
    {
        if (unit_ && running_)
            AudioOutputUnitStop(unit_);
        running_ = false;
    }

    void close() override
    {
        stop();
        if (!unit_)
            return;
        watch(false);
        AudioUnitUninitialize(unit_);
        AudioComponentInstanceDispose(unit_);
        unit_ = nullptr;
    }

    const char *name() const override { return "coreaudio"; }

    bool lost(std::string &why) override
    {
        poll();
        if (!lost_)
            return false;
        why = "no audio output device";
        return true;
    }

    bool deviceChanged(std::string &device) override
    {
        poll();
        if (!changed_)
            return false;
        changed_ = false;
        device = config_.device;
        return true;
    }

  private:
    static OSStatus onProperty(AudioObjectID, UInt32, const AudioObjectPropertyAddress *, void *ctx)
    {
        static_cast<CoreAudioBackend *>(ctx)->deviceMoved_ = true;
        return noErr;
    }

    void watch(bool on)
    {
        auto fn = on ? AudioObjectAddPropertyListener : AudioObjectRemovePropertyListener;
        fn(kAudioObjectSystemObject, &kDefaultOutputAddr, &CoreAudioBackend::onProperty, this);
        if (device_)
            fn(device_, &kAliveAddr, &CoreAudioBackend::onProperty, this);
    }

    // [main] the default output unit follows the default device by itself, so just track it
    void poll()
    {
        if (!deviceMoved_.exchange(false))
            return;
        auto now = defaultOutputDevice();
        if (now == kAudioObjectUnknown || (now == device_ && !alive(now))) {
            lost_ = true;
            return;
        }
        if (now == device_)
            return;
        watch(false);
        device_ = now;
        watch(true);
        config_.device = describeDevice(device_, config_.sampleRate);
        changed_ = true;
    }

    static OSStatus callback(void *ctx, AudioUnitRenderActionFlags *, const AudioTimeStamp *,
                             UInt32, UInt32 frames, AudioBufferList *io)
    {
        auto *self = static_cast<CoreAudioBackend *>(ctx);
        // midi is placed a block late, where it arrived in the block that has just gone by
        uint64_t now = mach_absolute_time();
        auto span = self->framesPerTick_ > 0 ? (uint64_t)(frames / self->framesPerTick_) : 0;
        float *outs[2];
        uint32_t n = std::min<uint32_t>(io->mNumberBuffers, 2);
        for (uint32_t i = 0; i < n; ++i)
            outs[i] = static_cast<float *>(io->mBuffers[i].mData);
        AudioBlock block;
        block.outputs = outs;
        block.outputChannels = n;
        block.frames = frames;
        block.midiHostTime = now > span ? now - span : 0;
        block.framesPerHostTick = self->framesPerTick_;
        self->render_(block);
        return noErr;
    }

    AudioUnit unit_{nullptr};
    AudioConfig config_;
    Render render_;
    bool running_{false};
    double framesPerTick_{0};
    AudioDeviceID device_{0};
    std::atomic<bool> deviceMoved_{false};
    bool lost_{false};
    bool changed_{false};
};

} // namespace

std::unique_ptr<AudioBackend> makeCoreAudioBackend()
{
    return std::make_unique<CoreAudioBackend>();
}

} // namespace deh

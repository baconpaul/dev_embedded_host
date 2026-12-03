#include "mac_platform.h"

#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>

#include <algorithm>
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
        double deviceRate = 0;
        if (AudioUnitGetProperty(unit_, kAudioOutputUnitProperty_CurrentDevice,
                                 kAudioUnitScope_Global, 0, &device, &size) == noErr &&
            device) {
            AudioObjectPropertyAddress nameAddr{kAudioObjectPropertyName,
                                                kAudioObjectPropertyScopeGlobal,
                                                kAudioObjectPropertyElementMain};
            CFStringRef name = nullptr;
            size = sizeof(name);
            if (AudioObjectGetPropertyData(device, &nameAddr, 0, nullptr, &size, &name) == noErr) {
                deviceName = cfString(name);
                CFRelease(name);
            }
            AudioObjectPropertyAddress rateAddr{kAudioDevicePropertyNominalSampleRate,
                                                kAudioObjectPropertyScopeGlobal,
                                                kAudioObjectPropertyElementMain};
            size = sizeof(deviceRate);
            AudioObjectGetPropertyData(device, &rateAddr, 0, nullptr, &size, &deviceRate);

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
        if (deviceRate > 0 && deviceRate != request.sampleRate)
            config_.device += " (device at " + std::to_string((int)deviceRate) + " Hz, converted)";
        actual = config_;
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
        AudioUnitUninitialize(unit_);
        AudioComponentInstanceDispose(unit_);
        unit_ = nullptr;
    }

    const char *name() const override { return "coreaudio"; }

  private:
    static OSStatus callback(void *ctx, AudioUnitRenderActionFlags *, const AudioTimeStamp *,
                             UInt32, UInt32 frames, AudioBufferList *io)
    {
        auto *self = static_cast<CoreAudioBackend *>(ctx);
        float *outs[2];
        uint32_t n = std::min<uint32_t>(io->mNumberBuffers, 2);
        for (uint32_t i = 0; i < n; ++i)
            outs[i] = static_cast<float *>(io->mBuffers[i].mData);
        AudioBlock block;
        block.outputs = outs;
        block.outputChannels = n;
        block.frames = frames;
        self->render_(block);
        return noErr;
    }

    AudioUnit unit_{nullptr};
    AudioConfig config_;
    Render render_;
    bool running_{false};
};

} // namespace

std::unique_ptr<AudioBackend> makeCoreAudioBackend()
{
    return std::make_unique<CoreAudioBackend>();
}

} // namespace deh

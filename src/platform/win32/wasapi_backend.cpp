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

#include <audioclient.h>
#include <avrt.h>
#include <ksmedia.h>
#include <mmdeviceapi.h>
#include <propvarutil.h>
#include <wrl/client.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

namespace deh
{
namespace
{

using Microsoft::WRL::ComPtr;

// PKEY_Device_FriendlyName, spelled out so no translation unit needs initguid.h
const PROPERTYKEY kFriendlyName{
    {0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

std::string hresultText(const char *what, HRESULT hr)
{
    char buf[96];
    std::snprintf(buf, sizeof(buf), "%s failed (0x%08lx)", what, (unsigned long)hr);
    return buf;
}

std::string friendlyName(IMMDevice *device)
{
    ComPtr<IPropertyStore> props;
    std::string r = "default output";
    if (FAILED(device->OpenPropertyStore(STGM_READ, &props)))
        return r;
    PROPVARIANT v;
    PropVariantInit(&v);
    if (SUCCEEDED(props->GetValue(kFriendlyName, &v)) && v.vt == VT_LPWSTR && v.pwszVal)
        r = win32::narrow(v.pwszVal);
    PropVariantClear(&v);
    return r;
}

// tells the backend when the default render device moves; reference counted as com wants
class DeviceWatcher : public IMMNotificationClient
{
  public:
    explicit DeviceWatcher(std::atomic<bool> &changed) : changed_(changed) {}

    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        ULONG r = --refs_;
        if (r == 0)
            delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void **out) override
    {
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IMMNotificationClient)) {
            AddRef();
            *out = static_cast<IMMNotificationClient *>(this);
            return S_OK;
        }
        *out = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override
    {
        if (flow == eRender && role == eConsole)
            changed_ = true;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override
    {
        return S_OK;
    }

  private:
    std::atomic<bool> &changed_;
    std::atomic<ULONG> refs_{1};
};

class WasapiBackend : public AudioBackend
{
  public:
    ~WasapiBackend() override { close(); }

    bool open(const AudioRequest &request, AudioConfig &actual, std::string &err) override
    {
        close();
        if (request.sampleRate <= 0 || request.blockSize == 0) {
            err = "bad sample rate or block size";
            return false;
        }
        request_ = request;
        HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                      IID_PPV_ARGS(&enumerator_));
        if (FAILED(hr)) {
            err = hresultText("creating the device enumerator", hr);
            return false;
        }
        if (!openDevice(err)) {
            enumerator_.Reset();
            return false;
        }
        config_.sampleRate = request.sampleRate;
        // the plugin never sees more than this; larger callbacks are split by the instance
        config_.maxFrames = request.blockSize;
        config_.outputChannels = 2;
        config_.device = deviceName_;
        actual = config_;
        framesPerTick_ = request.sampleRate / win32::qpcFrequency();
        lost_ = changed_ = false;
        defaultMoved_ = invalidated_ = false;
        watcher_ = new DeviceWatcher(defaultMoved_);
        enumerator_->RegisterEndpointNotificationCallback(watcher_);
        return true;
    }

    bool start(Render render, std::string &err) override
    {
        if (!client_) {
            err = "not open";
            return false;
        }
        render_ = std::move(render);
        return startStream(err);
    }

    void stop() override
    {
        running_ = false;
        if (event_)
            SetEvent(event_);
        if (thread_.joinable())
            thread_.join();
        if (client_)
            client_->Stop();
    }

    void close() override
    {
        stop();
        if (watcher_) {
            if (enumerator_)
                enumerator_->UnregisterEndpointNotificationCallback(watcher_);
            watcher_->Release();
            watcher_ = nullptr;
        }
        closeDevice();
        enumerator_.Reset();
    }

    const char *name() const override { return "wasapi"; }

    bool lost(std::string &why) override
    {
        poll();
        if (!lost_)
            return false;
        why = lostWhy_;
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
    bool openDevice(std::string &err)
    {
        HRESULT hr = enumerator_->GetDefaultAudioEndpoint(eRender, eConsole, &device_);
        if (FAILED(hr)) {
            err = "no default audio output";
            return false;
        }
        hr = device_->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, &client_);
        if (FAILED(hr)) {
            err = hresultText("IMMDevice::Activate", hr);
            closeDevice();
            return false;
        }
        DWORD deviceRate = 0;
        WAVEFORMATEX *mix = nullptr;
        if (SUCCEEDED(client_->GetMixFormat(&mix)) && mix) {
            deviceRate = mix->nSamplesPerSec;
            CoTaskMemFree(mix);
        }

        // stereo float at the rate asked for; windows converts to the device's mix format
        auto rate = (DWORD)request_.sampleRate;
        WAVEFORMATEXTENSIBLE fmt{};
        fmt.Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
        fmt.Format.nChannels = 2;
        fmt.Format.nSamplesPerSec = rate;
        fmt.Format.wBitsPerSample = 32;
        fmt.Format.nBlockAlign = 2 * sizeof(float);
        fmt.Format.nAvgBytesPerSec = rate * fmt.Format.nBlockAlign;
        fmt.Format.cbSize = sizeof(fmt) - sizeof(WAVEFORMATEX);
        fmt.Samples.wValidBitsPerSample = 32;
        fmt.dwChannelMask = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
        fmt.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
        // two of our blocks; shared mode raises it to the engine's minimum if that is more
        auto duration = (REFERENCE_TIME)(2.0 * request_.blockSize / request_.sampleRate * 1e7);
        DWORD flags = AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                      AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY;
        hr = client_->Initialize(AUDCLNT_SHAREMODE_SHARED, flags, duration, 0, &fmt.Format,
                                 nullptr);
        if (FAILED(hr)) {
            err = hresultText("IAudioClient::Initialize", hr);
            closeDevice();
            return false;
        }
        if (FAILED(hr = client_->GetBufferSize(&bufferFrames_)) ||
            FAILED(hr = client_->GetService(IID_PPV_ARGS(&renderClient_)))) {
            err = hresultText("setting up the render client", hr);
            closeDevice();
            return false;
        }
        event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!event_ || FAILED(hr = client_->SetEventHandle(event_))) {
            err = hresultText("IAudioClient::SetEventHandle", hr);
            closeDevice();
            return false;
        }
        left_.assign(bufferFrames_, 0.f);
        right_.assign(bufferFrames_, 0.f);
        deviceName_ = friendlyName(device_.Get());
        if (deviceRate && deviceRate != rate)
            deviceName_ += " (device at " + std::to_string(deviceRate) + " Hz, converted)";
        return true;
    }

    void closeDevice()
    {
        renderClient_.Reset();
        client_.Reset();
        device_.Reset();
        if (event_) {
            CloseHandle(event_);
            event_ = nullptr;
        }
    }

    bool startStream(std::string &err)
    {
        // silence in the whole buffer first, so the start does not underrun
        BYTE *data = nullptr;
        if (SUCCEEDED(renderClient_->GetBuffer(bufferFrames_, &data)))
            renderClient_->ReleaseBuffer(bufferFrames_, AUDCLNT_BUFFERFLAGS_SILENT);
        HRESULT hr = client_->Start();
        if (FAILED(hr)) {
            err = hresultText("IAudioClient::Start", hr);
            return false;
        }
        running_ = true;
        thread_ = std::thread([this] { run(); });
        return true;
    }

    void run()
    {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        DWORD taskIndex = 0;
        HANDLE task = AvSetMmThreadCharacteristicsW(L"Pro Audio", &taskIndex);
        float *outs[2] = {left_.data(), right_.data()};
        while (running_) {
            DWORD r = WaitForSingleObject(event_, 200);
            if (!running_)
                break;
            if (r != WAIT_OBJECT_0)
                continue;
            UINT32 padding = 0;
            BYTE *data = nullptr;
            HRESULT hr = client_->GetCurrentPadding(&padding);
            UINT32 frames = SUCCEEDED(hr) ? bufferFrames_ - padding : 0;
            if (SUCCEEDED(hr) && frames == 0)
                continue;
            if (SUCCEEDED(hr))
                hr = renderClient_->GetBuffer(frames, &data);
            if (FAILED(hr)) {
                // unplugged, or the format changed under us; the main thread reopens
                invalidated_ = true;
                break;
            }
            // midi is placed a block late, where it arrived in the block that has just gone by
            uint64_t now = win32::qpcNow();
            auto span = framesPerTick_ > 0 ? (uint64_t)(frames / framesPerTick_) : 0;
            AudioBlock block;
            block.outputs = outs;
            block.outputChannels = 2;
            block.frames = frames;
            block.midiHostTime = now > span ? now - span : 0;
            block.framesPerHostTick = framesPerTick_;
            render_(block);
            auto *out = reinterpret_cast<float *>(data);
            for (UINT32 i = 0; i < frames; ++i) {
                out[2 * i] = left_[i];
                out[2 * i + 1] = right_[i];
            }
            renderClient_->ReleaseBuffer(frames, 0);
        }
        if (task)
            AvRevertMmThreadCharacteristics(task);
        CoUninitialize();
    }

    // [main] follows the default device, or a lost one, by reopening on the new default
    void poll()
    {
        if (lost_ || !enumerator_)
            return;
        bool moved = defaultMoved_.exchange(false);
        if (!moved && !invalidated_)
            return;
        bool wasRunning = running_ || invalidated_;
        stop();
        closeDevice();
        invalidated_ = false;
        std::string err;
        if (!openDevice(err) || (wasRunning && !startStream(err))) {
            lost_ = true;
            lostWhy_ = err.empty() ? "no audio output device" : err;
            return;
        }
        if (deviceName_ != config_.device) {
            config_.device = deviceName_;
            changed_ = true;
        }
    }

    AudioRequest request_;
    AudioConfig config_;
    Render render_;
    ComPtr<IMMDeviceEnumerator> enumerator_;
    ComPtr<IMMDevice> device_;
    ComPtr<IAudioClient> client_;
    ComPtr<IAudioRenderClient> renderClient_;
    DeviceWatcher *watcher_{nullptr};
    HANDLE event_{nullptr};
    UINT32 bufferFrames_{0};
    std::vector<float> left_, right_;
    std::string deviceName_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> defaultMoved_{false};
    std::atomic<bool> invalidated_{false};
    double framesPerTick_{0};
    bool lost_{false};
    std::string lostWhy_;
    bool changed_{false};
};

} // namespace

std::unique_ptr<AudioBackend> makeWasapiBackend()
{
    return std::make_unique<WasapiBackend>();
}

} // namespace deh

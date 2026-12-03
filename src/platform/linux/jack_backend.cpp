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

#include "jack_backend.h"

#include "jack_ports.h"

#include <jack/jack.h>
#include <jack/midiport.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <thread>

namespace deh
{
namespace
{

constexpr const char *kClientName = "dev_embedded_host";
constexpr uint32_t kMaxMidiPerCycle = 512;

std::vector<std::string> portList(jack_client_t *client, const char *type, unsigned long flags)
{
    std::vector<std::string> r;
    const char **ports = jack_get_ports(client, nullptr, type, flags);
    if (!ports)
        return r;
    for (auto **p = ports; *p; ++p)
        r.emplace_back(*p);
    jack_free(ports);
    return r;
}

std::vector<std::string> portAliases(jack_client_t *client, const std::string &name)
{
    std::vector<std::string> r;
    auto *port = jack_port_by_name(client, name.c_str());
    if (!port)
        return r;
    auto size = (size_t)jack_port_name_size();
    std::vector<char> a(size), b(size);
    char *both[2] = {a.data(), b.data()};
    int n = jack_port_get_aliases(port, both);
    for (int i = 0; i < n; ++i)
        r.emplace_back(both[i]);
    return r;
}

class JackBackend : public AudioBackend
{
  public:
    ~JackBackend() override { close(); }

    bool open(const AudioRequest &request, AudioConfig &actual, std::string &err) override
    {
        close();
        jack_status_t status{};
        client_ = jack_client_open(kClientName, JackNoStartServer, &status);
        if (!client_) {
            char buf[128];
            std::snprintf(buf, sizeof(buf),
                          "no JACK server (status 0x%x); start one or run under pw-jack",
                          (unsigned)status);
            err = buf;
            return false;
        }
        shutdown_ = false;
        outs_[0] =
            jack_port_register(client_, "out_1", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
        outs_[1] =
            jack_port_register(client_, "out_2", JACK_DEFAULT_AUDIO_TYPE, JackPortIsOutput, 0);
        midiIn_ =
            jack_port_register(client_, "midi_in", JACK_DEFAULT_MIDI_TYPE, JackPortIsInput, 0);
        if (!outs_[0] || !outs_[1] || !midiIn_ ||
            jack_set_process_callback(client_, &JackBackend::onProcess, this) ||
            jack_set_buffer_size_callback(client_, &JackBackend::onBufferSize, this) ||
            jack_set_sample_rate_callback(client_, &JackBackend::onSampleRate, this)) {
            err = "could not set up the JACK client";
            close();
            return false;
        }
        jack_on_info_shutdown(client_, &JackBackend::onShutdown, this);

        config_ = {};
        config_.sampleRate = jack_get_sample_rate(client_);
        config_.maxFrames = jack_get_buffer_size(client_);
        config_.outputChannels = 2;
        config_.device = std::string("client ") + jack_get_client_name(client_);
        serverRate_ = (uint32_t)config_.sampleRate;
        serverFrames_ = config_.maxFrames;

        std::vector<JackPortNames> sources;
        for (auto &n :
             portList(client_, JACK_DEFAULT_MIDI_TYPE, JackPortIsPhysical | JackPortIsOutput)) {
            sources.push_back({n, portAliases(client_, n)});
            config_.midiSources.push_back(n);
        }
        for (auto i : selectJackMidiSources(request.midi, sources))
            config_.midiOpened.push_back(sources[i].name);
        actual = config_;
        return true;
    }

    bool start(Render render, std::string &err) override
    {
        if (!client_ || shutdown_) {
            err = client_ ? "the JACK server has shut down" : "not open";
            return false;
        }
        render_ = std::move(render);
        running_ = true;
        if (active_)
            return true;
        if (jack_activate(client_)) {
            running_ = false;
            err = "jack_activate failed";
            return false;
        }
        active_ = true;
        connect();
        return true;
    }

    // the client stays active so its connections survive a plugin restart
    void stop() override
    {
        running_ = false;
        // only a server that shut us down may never finish its cycle
        auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        while (inRender_) {
            auto now = std::chrono::steady_clock::now();
            if (!shutdown_)
                giveUp = now + std::chrono::seconds(1);
            else if (now >= giveUp)
                break;
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
    }

    void close() override
    {
        stop();
        if (!client_)
            return;
        if (active_ && !shutdown_)
            jack_deactivate(client_);
        active_ = false;
        jack_client_close(client_);
        client_ = nullptr;
        outs_ = {};
        midiIn_ = nullptr;
        if (auto dropped = midiDropped_.exchange(0))
            std::fprintf(stderr, "[host] jack: dropped %u midi events, over %u in one cycle\n",
                         dropped, kMaxMidiPerCycle);
    }

    const char *name() const override { return "jack"; }
    bool deliversMidi() const override { return true; }

    bool configChanged(AudioConfig &actual) override
    {
        if (!client_ || shutdown_)
            return false;
        uint32_t frames = serverFrames_, rate = serverRate_;
        if (!frames || !rate || (frames == config_.maxFrames && rate == config_.sampleRate))
            return false;
        config_.maxFrames = frames;
        config_.sampleRate = rate;
        actual = config_;
        return true;
    }

    bool lost(std::string &why) override
    {
        if (!shutdown_)
            return false;
        why = "the JACK server shut down";
        if (shutdownReason_[0])
            why += std::string(" (") + shutdownReason_ + ")";
        return true;
    }

  private:
    void connect()
    {
        auto physical =
            portList(client_, JACK_DEFAULT_AUDIO_TYPE, JackPortIsPhysical | JackPortIsInput);
        auto playback = pickPlaybackPorts(physical, 2);
        if (playback.empty())
            std::fprintf(stderr, "[host] jack: no physical playback ports to connect to\n");
        for (size_t i = 0; i < playback.size(); ++i)
            if (jack_connect(client_, jack_port_name(outs_[i]), playback[i].c_str()))
                std::fprintf(stderr, "[host] jack: could not connect %s to %s\n",
                             jack_port_name(outs_[i]), playback[i].c_str());
        for (auto &src : config_.midiOpened)
            if (jack_connect(client_, src.c_str(), jack_port_name(midiIn_)))
                std::fprintf(stderr, "[host] jack: could not connect %s to %s\n", src.c_str(),
                             jack_port_name(midiIn_));
    }

    static int onProcess(jack_nframes_t frames, void *arg)
    {
        auto *self = static_cast<JackBackend *>(arg);
        self->inRender_ = true;
        self->process(frames);
        self->inRender_ = false;
        return 0;
    }

    void process(jack_nframes_t frames)
    {
        float *outs[2];
        for (int i = 0; i < 2; ++i)
            outs[i] = static_cast<float *>(jack_port_get_buffer(outs_[i], frames));
        if (frames == 0)
            return;

        uint32_t count = 0;
        void *midiBuf = jack_port_get_buffer(midiIn_, frames);
        uint32_t events = midiBuf ? jack_midi_get_event_count(midiBuf) : 0;
        for (uint32_t i = 0; i < events; ++i) {
            jack_midi_event_t ev;
            if (jack_midi_event_get(&ev, midiBuf, i))
                continue;
            MidiEvent m;
            if (!makeMidiEvent(ev.buffer, ev.size, std::min(ev.time, frames - 1), m))
                continue;
            if (count < kMaxMidiPerCycle)
                midi_[count++] = m;
            else
                midiDropped_.fetch_add(1, std::memory_order_relaxed);
        }

        if (!running_) {
            for (auto *o : outs)
                std::fill(o, o + frames, 0.f);
            return;
        }
        AudioBlock block;
        block.outputs = outs;
        block.outputChannels = 2;
        block.frames = frames;
        block.midi = midi_.data();
        block.midiCount = count;
        render_(block);
    }

    static int onBufferSize(jack_nframes_t frames, void *arg)
    {
        static_cast<JackBackend *>(arg)->serverFrames_ = frames;
        return 0;
    }

    static int onSampleRate(jack_nframes_t rate, void *arg)
    {
        static_cast<JackBackend *>(arg)->serverRate_ = rate;
        return 0;
    }

    static void onShutdown(jack_status_t, const char *reason, void *arg)
    {
        auto *self = static_cast<JackBackend *>(arg);
        if (reason)
            std::snprintf(self->shutdownReason_, sizeof(self->shutdownReason_), "%s", reason);
        self->shutdown_ = true;
    }

    jack_client_t *client_{nullptr};
    std::array<jack_port_t *, 2> outs_{};
    jack_port_t *midiIn_{nullptr};
    AudioConfig config_;
    Render render_;
    bool active_{false};
    std::atomic<bool> running_{false};
    std::atomic<bool> inRender_{false};
    std::atomic<bool> shutdown_{false};
    char shutdownReason_[256]{};
    std::atomic<uint32_t> serverFrames_{0}, serverRate_{0};
    std::atomic<uint32_t> midiDropped_{0};
    std::array<MidiEvent, kMaxMidiPerCycle> midi_{};
};

} // namespace

std::unique_ptr<AudioBackend> makeJackBackend()
{
    return std::make_unique<JackBackend>();
}

} // namespace deh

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

#include "audio_backend.h"

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

namespace deh
{
namespace
{
class NullAudioBackend : public AudioBackend
{
  public:
    ~NullAudioBackend() override { close(); }

    bool open(const AudioRequest &request, AudioConfig &actual, std::string &err) override
    {
        if (request.sampleRate <= 0 || request.blockSize == 0) {
            err = "bad sample rate or block size";
            return false;
        }
        config_.sampleRate = request.sampleRate;
        config_.maxFrames = request.blockSize;
        config_.outputChannels = 2;
        config_.device = "null";
        left_.assign(config_.maxFrames, 0.f);
        right_.assign(config_.maxFrames, 0.f);
        actual = config_;
        return true;
    }

    bool start(Render render, std::string &err) override
    {
        if (config_.maxFrames == 0) {
            err = "not open";
            return false;
        }
        render_ = std::move(render);
        running_ = true;
        thread_ = std::thread([this] { run(); });
        return true;
    }

    void stop() override
    {
        running_ = false;
        if (thread_.joinable())
            thread_.join();
    }

    void close() override { stop(); }

    const char *name() const override { return "null"; }

  private:
    void run()
    {
        float *outs[2] = {left_.data(), right_.data()};
        AudioBlock block;
        block.outputs = outs;
        block.outputChannels = 2;
        block.frames = config_.maxFrames;
        auto period = std::chrono::duration_cast<std::chrono::steady_clock::duration>(
            std::chrono::duration<double>(config_.maxFrames / config_.sampleRate));
        auto next = std::chrono::steady_clock::now();
        while (running_) {
            render_(block);
            next += period;
            // after a stall, carry on from now rather than rendering every missed block at once
            auto now = std::chrono::steady_clock::now();
            if (now - next > 4 * period)
                next = now;
            std::this_thread::sleep_until(next);
        }
    }

    AudioConfig config_;
    std::vector<float> left_, right_;
    Render render_;
    std::atomic<bool> running_{false};
    std::thread thread_;
};
} // namespace

std::unique_ptr<AudioBackend> makeNullAudioBackend()
{
    return std::make_unique<NullAudioBackend>();
}

} // namespace deh

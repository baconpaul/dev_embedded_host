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

#include "session.h"
#include "util.h"

#include <cstdio>

namespace deh
{

Session::Session(MainLoop &loop, embedded::Device device) : loop_(loop), device_(std::move(device))
{}

Session::~Session()
{
    shutdown();
}

bool Session::load(const std::string &path, const std::string &pluginId, std::string &err)
{
    library_ = PluginLibrary::open(path, err);
    if (!library_)
        return false;
    auto *desc = library_->find(pluginId);
    if (!desc) {
        err = pluginId.empty() ? "the bundle has no plugins" : "no plugin with id " + pluginId;
        return false;
    }
    return load(library_->factory(), desc, err);
}

bool Session::load(const clap_plugin_factory_t *factory, const clap_plugin_descriptor_t *desc,
                   std::string &err)
{
    instance_ = std::make_unique<PluginInstance>(loop_, device_);
    if (!instance_->create(factory, desc, err)) {
        instance_.reset();
        return false;
    }
    instance_->setRestartHandler([this] { restart("plugin requested a restart"); });
    idleTimer_ = loop_.addTimer(10, [this] {
        if (instance_)
            instance_->idle();
        checkAudio();
    });
    return true;
}

bool Session::startAudio(std::unique_ptr<AudioBackend> backend, const AudioRequest &request,
                         std::string &err)
{
    startFailure_ = AudioStartFailure::Backend;
    if (!instance_ || !backend) {
        err = "nothing to start";
        return false;
    }
    audio_ = std::move(backend);
    if (!audio_->open(request, audioConfig_, err)) {
        audio_.reset();
        return false;
    }
    if (!instance_->activate(audioConfig_, err)) {
        startFailure_ = AudioStartFailure::Plugin;
        audio_->close();
        audio_.reset();
        return false;
    }
    auto *inst = instance_.get();
    if (!audio_->start([inst](const AudioBlock &b) { inst->process(b); }, err)) {
        instance_->deactivate();
        audio_->close();
        audio_.reset();
        return false;
    }
    startFailure_ = AudioStartFailure::None;
    audioRunning_ = true;
    instance_->setAudioRunning(true);
    return true;
}

bool Session::startMidi(std::unique_ptr<MidiInput> midi, const MidiSelection &selection,
                        std::vector<std::string> &opened, std::string &err)
{
    if (!instance_ || !midi) {
        err = "nothing to start";
        return false;
    }
    midi_ = std::move(midi);
    auto *inst = instance_.get();
    return midi_->open(
        selection,
        [inst](const MidiEvent &ev) {
            if (!inst->pushMidi(ev))
                std::fprintf(stderr, "[host] midi queue full, dropped a message\n");
        },
        opened, err);
}

void Session::stopProcessingAndAudio()
{
    if (!audio_ || !audioRunning_)
        return;
    // stop_processing belongs to the audio thread, so let the last callbacks make it
    instance_->requestStopProcessing();
    waitUntil([this] { return audioLost_ || instance_->processingStopped(); });
    audio_->stop();
    audioRunning_ = false;
    instance_->setAudioRunning(false);
    // only now that no callback can run
    instance_->stopProcessingWithoutAudioThread();
}

void Session::checkAudio()
{
    if (!instance_ || !audio_ || !audioRunning_ || audioLost_)
        return;
    std::string why;
    if (audio_->lost(why)) {
        audioLost_ = true;
        if (audioLostHandler_)
            audioLostHandler_(why);
        return;
    }
    AudioConfig changed;
    if (audio_->configChanged(changed)) {
        audioConfig_ = changed;
        char msg[96];
        std::snprintf(msg, sizeof(msg), "audio is now %g Hz, max block %u", changed.sampleRate,
                      changed.maxFrames);
        restart(msg);
        return;
    }
    std::string device;
    if (audio_->deviceChanged(device)) {
        audioConfig_.device = device;
        std::fprintf(stderr, "[host] audio output is now %s\n", device.c_str());
    }
}

void Session::restart(const char *why)
{
    if (!instance_ || !audio_ || audioLost_)
        return;
    std::fprintf(stderr, "[host] %s; restarting the plugin\n", why);
    stopProcessingAndAudio();
    instance_->deactivate();
    std::string err;
    if (!instance_->activate(audioConfig_, err)) {
        std::fprintf(stderr, "[host] reactivation failed: %s\n", err.c_str());
        return;
    }
    auto *inst = instance_.get();
    if (!audio_->start([inst](const AudioBlock &b) { inst->process(b); }, err)) {
        std::fprintf(stderr, "[host] audio restart failed: %s\n", err.c_str());
        return;
    }
    audioRunning_ = true;
    instance_->setAudioRunning(true);
}

void Session::shutdown()
{
    if (midi_) {
        midi_->close();
        midi_.reset();
    }
    if (instance_) {
        stopProcessingAndAudio();
        processedFrames_ = instance_->processedFrames();
    }
    if (audio_) {
        audio_->close();
        audio_.reset();
    }
    if (idleTimer_) {
        loop_.removeTimer(idleTimer_);
        idleTimer_ = 0;
    }
    if (instance_) {
        instance_->deactivate();
        instance_->destroy();
        instance_.reset();
    }
    library_.reset();
}

} // namespace deh

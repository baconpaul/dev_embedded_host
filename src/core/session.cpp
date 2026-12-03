#include "session.h"

#include <chrono>
#include <cstdio>
#include <thread>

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
    instance_ = std::make_unique<PluginInstance>(loop_, device_);
    if (!instance_->create(*library_, desc, err)) {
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
    if (!instance_ || !backend) {
        err = "nothing to start";
        return false;
    }
    audio_ = std::move(backend);
    if (!audio_->open(request, audioConfig_, err))
        return false;
    if (!instance_->activate(audioConfig_, err))
        return false;
    auto *inst = instance_.get();
    if (!audio_->start([inst](const AudioBlock &b) { inst->process(b); }, err)) {
        instance_->deactivate();
        return false;
    }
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
    auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
    while (!audioLost_ && !instance_->processingStopped() &&
           std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    audio_->stop();
    audioRunning_ = false;
    instance_->setAudioRunning(false);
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

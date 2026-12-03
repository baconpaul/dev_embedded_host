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

#ifndef DEH_CORE_SESSION_H
#define DEH_CORE_SESSION_H

#include "audio_backend.h"
#include "midi_input.h"
#include "platform.h"
#include "plugin_instance.h"
#include "plugin_library.h"

#include <cassert>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace deh
{

enum class AudioStartFailure
{
    None,
    // the backend could not open or start; another backend may work
    Backend,
    // the plugin's own activate failed, so no backend will help
    Plugin
};

// owns the loaded library, the one plugin instance and its audio and midi; main thread only
class Session
{
  public:
    explicit Session(MainLoop &loop, embedded::Device device = embedded::makeHandheld());
    ~Session();

    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

    bool load(const std::string &path, const std::string &pluginId, std::string &err);
    // from a factory in this process, for tests; library() stays null
    bool load(const clap_plugin_factory_t *factory, const clap_plugin_descriptor_t *desc,
              std::string &err);
    PluginLibrary *library() { return library_.get(); }
    PluginInstance &plugin()
    {
        assert(instance_);
        return *instance_;
    }

    // opens the backend, activates at its real rate and block size, then starts it
    bool startAudio(std::unique_ptr<AudioBackend> backend, const AudioRequest &request,
                    std::string &err);
    // why the last startAudio failed
    AudioStartFailure audioStartFailure() const { return startFailure_; }
    const AudioConfig &audioConfig() const { return audioConfig_; }
    // valid after shutdown
    int64_t processedFrames() const { return processedFrames_; }
    AudioBackend *audioBackend() { return audio_.get(); }
    // [main] called once if the audio backend goes away while running
    void setAudioLostHandler(std::function<void(const std::string &why)> fn)
    {
        audioLostHandler_ = std::move(fn);
    }

    bool startMidi(std::unique_ptr<MidiInput> midi, const MidiSelection &selection,
                   std::vector<std::string> &opened, std::string &err);

    // stop midi, stop processing on the audio thread, stop audio, deactivate, destroy
    void shutdown();

  private:
    void stopProcessingAndAudio();
    void restart(const char *why);
    void checkAudio();

    MainLoop &loop_;
    embedded::Device device_;
    std::unique_ptr<PluginLibrary> library_;
    std::unique_ptr<PluginInstance> instance_;
    std::unique_ptr<AudioBackend> audio_;
    std::unique_ptr<MidiInput> midi_;
    AudioConfig audioConfig_;
    MainLoop::TimerId idleTimer_{0};
    bool audioRunning_{false};
    bool audioLost_{false};
    AudioStartFailure startFailure_{AudioStartFailure::None};
    std::function<void(const std::string &)> audioLostHandler_;
    int64_t processedFrames_{0};
};

} // namespace deh

#endif // DEH_CORE_SESSION_H

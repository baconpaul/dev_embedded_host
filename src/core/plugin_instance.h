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

#ifndef DEH_CORE_PLUGIN_INSTANCE_H
#define DEH_CORE_PLUGIN_INSTANCE_H

#include "audio_backend.h"
#include "embedded/embedded_host.h"
#include "event_list.h"
#include "midi.h"
#include "platform.h"
#include "plugin_library.h"
#include "spsc_queue.h"

#include <clap/clap.h>

#include <array>
#include <atomic>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace deh
{

// one plugin and the clap_host_t it sees; shared by every view of it
class PluginInstance
{
  public:
    // the plugin's clap.gui requests, delivered on the main thread
    class GuiHandler
    {
      public:
        virtual ~GuiHandler() = default;
        virtual bool requestResize(uint32_t width, uint32_t height) = 0;
        virtual bool requestShow() = 0;
        virtual bool requestHide() = 0;
        virtual void resizeHintsChanged() = 0;
        virtual void closed(bool wasDestroyed) = 0;
    };

    // what host side views hear about, on the main thread
    class Observer
    {
      public:
        virtual ~Observer() = default;
        // a value the plugin reported or the host sent it
        virtual void paramValueChanged(clap_id id, double value) {}
        // the plugin began an edit of its own, from its gui or its hardware
        virtual void paramGestureBegan(clap_id id) {}
        virtual void paramsRescanned(clap_param_rescan_flags flags) {}
        virtual void remoteControlsChanged() {}
        virtual void remoteControlsPageSuggested(clap_id pageId) {}
        // a null load key arrives as empty
        virtual void presetLoaded(uint32_t kind, const std::string &location,
                                  const std::string &loadKey)
        {}
        virtual void presetLoadFailed(uint32_t kind, const std::string &location,
                                      const std::string &loadKey, int32_t osError,
                                      const std::string &message)
        {}
    };

    struct ParamChange
    {
        clap_id id{CLAP_INVALID_ID};
        double value{0};
        // only the plugin's output carries gestures
        bool gestureBegin{false};
    };

    explicit PluginInstance(MainLoop &loop, embedded::Device device = embedded::makeHandheld());
    ~PluginInstance();

    PluginInstance(const PluginInstance &) = delete;
    PluginInstance &operator=(const PluginInstance &) = delete;

    bool create(const PluginLibrary &library, const clap_plugin_descriptor_t *desc,
                std::string &err);
    // from a factory in this process, for tests
    bool create(const clap_plugin_factory_t *factory, const clap_plugin_descriptor_t *desc,
                std::string &err);
    // [main] deactivates if needed, then destroys
    void destroy();

    const clap_plugin_t *plugin() const { return plugin_; }
    const clap_plugin_descriptor_t *descriptor() const { return plugin_ ? plugin_->desc : nullptr; }
    const void *extension(const char *id) const;

    const clap_plugin_gui_t *gui() const { return gui_; }
    const clap_plugin_params_t *params() const { return params_; }
    const clap_plugin_audio_ports_t *audioPorts() const { return audioPorts_; }
    const clap_plugin_note_ports_t *notePorts() const { return notePorts_; }
    const clap_plugin_remote_controls_t *remoteControls() const { return remoteControls_; }
    const clap_plugin_latency_t *latency() const { return latency_; }
    const clap_plugin_state_t *state() const { return state_; }
    const clap_plugin_preset_load_t *presetLoad() const { return presetLoad_; }
    // [main] the plugin may call loaded or on_error before this returns
    bool loadPreset(uint32_t kind, const char *location, const char *loadKey);
    embedded::EmbeddedHost &embedded() { return *embedded_; }
    const embedded::EmbeddedHost &embedded() const { return *embedded_; }

    // [main] activates with the backend's real rate and largest block
    bool activate(const AudioConfig &config, std::string &err);
    void deactivate();
    bool active() const { return active_.load(); }
    NoteDialect noteDialect() const { return (NoteDialect)noteRoute_.load().dialect; }

    // [audio] renders one backend callback, splitting it into blocks of at most maxFrames
    void process(const AudioBlock &block);
    // [main] asks the audio thread to call stop_processing in its next callback
    void requestStopProcessing() { stopRequested_ = true; }
    bool processingStopped() const { return !processing_.load(); }
    // [main] lets the audio thread start processing again after a stop request
    void requestStartProcessing();
    // [main] whether an audio thread is calling process, so stops can wait for it
    void setAudioRunning(bool running) { audioRunning_ = running; }
    // [main] the device sleeps and wakes; without an audio thread, pumpAudio runs a block
    void suspendDevice(const std::function<void()> &pumpAudio = {});
    void resumeDevice();
    // [main] for when the audio thread is gone before it could stop processing
    void stopProcessingWithoutAudioThread();

    // [midi] single producer
    bool pushMidi(const MidiEvent &ev)
    {
        midiReceived_.fetch_add(1, std::memory_order_relaxed);
        return midiQueue_.push(ev);
    }
    uint32_t midiReceived() const { return midiReceived_.load(); }
    // [main] sent in order with the next process or flush; a host edit carries no gesture
    bool setParamValue(clap_id id, double value);
    // [main] observers must remove themselves before they go away
    void addObserver(Observer *o);
    void removeObserver(Observer *o);

    // [main] periodic: on_main_thread, flushes, param outputs, restart requests
    void idle();
    void setGuiHandler(GuiHandler *h) { guiHandler_ = h; }
    void setRestartHandler(std::function<void()> fn) { restartHandler_ = std::move(fn); }

    // frames processed so far; read on the main thread only once audio has stopped
    int64_t processedFrames() const { return steadyTime_; }
    // process calls which returned CLAP_PROCESS_ERROR
    uint32_t processErrors() const { return processErrors_.load(); }
    // events lost because the block's input list was full
    uint32_t droppedEvents() const { return droppedEvents_.load(); }

  private:
    static PluginInstance *from(const clap_host_t *h)
    {
        return static_cast<PluginInstance *>(h->host_data);
    }
    static const void *hostGetExtension(const clap_host_t *h, const char *id);
    static bool outputSink(void *ctx, const clap_event_header_t *ev);
    static bool mainFlushSink(void *ctx, const clap_event_header_t *ev);
    template <typename Fn> static bool guiRequest(const clap_host_t *h, Fn fn);
    template <typename T> const T *findExtension(const char *id, const char *compatId = nullptr);

    bool checkMainThread(const char *what) const;
    void log(clap_log_severity severity, const char *msg) const;
    void runOnMain(std::function<void()> fn);
    void queryExtensions();
    void removeTimersAndFds(bool warn);
    void refreshNoteDialect();
    bool buildBuffers(uint32_t maxFrames, std::string &err);
    void takeQueuedMidi(const AudioBlock &block);
    void processChunk(const AudioBlock &block, uint32_t offset, uint32_t frames);
    void silence(const AudioBlock &block);
    static bool pushParamEvent(InputEventList &list, const ParamChange &pc);
    void takeParamChanges(InputEventList &list);
    void flushOnAudio();
    void flushOnMain();
    template <typename Fn> void notify(Fn &&fn);

    MainLoop &loop_;
    clap_host_t host_{};
    const clap_plugin_t *plugin_{nullptr};

    const clap_plugin_gui_t *gui_{nullptr};
    const clap_plugin_params_t *params_{nullptr};
    const clap_plugin_audio_ports_t *audioPorts_{nullptr};
    const clap_plugin_note_ports_t *notePorts_{nullptr};
    const clap_plugin_remote_controls_t *remoteControls_{nullptr};
    const clap_plugin_latency_t *latency_{nullptr};
    const clap_plugin_state_t *state_{nullptr};
    const clap_plugin_preset_load_t *presetLoad_{nullptr};
    const clap_plugin_timer_support_t *timerExt_{nullptr};
    const clap_plugin_posix_fd_support_t *fdExt_{nullptr};

    std::atomic<bool> active_{false};
    std::atomic<bool> processing_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> startFailed_{false};
    bool justStarted_{false};
    bool activating_{false};
    std::atomic<uint32_t> processErrors_{0};
    std::atomic<uint32_t> midiReceived_{0};
    std::atomic<uint32_t> droppedEvents_{0};
    uint32_t reportedDrops_{0};
    bool audioRunning_{false};
    // one atomic, as the audio thread reads it while a rescan may rewrite it
    struct NoteRoute
    {
        uint32_t supported{0};
        uint16_t port{0};
        uint8_t dialect{(uint8_t)NoteDialect::None};
    };
    std::atomic<NoteRoute> noteRoute_{NoteRoute{}};
    uint32_t maxFrames_{0};
    int64_t steadyTime_{0};

    struct Port
    {
        std::vector<std::vector<float>> channels;
        std::vector<float *> pointers;
    };
    std::vector<Port> inPorts_, outPorts_;
    std::vector<clap_audio_buffer_t> inBuffers_, outBuffers_;
    int mainOut_{-1};

    InputEventList inEvents_;
    OutputEventList outEvents_;
    SpscQueue<MidiEvent, 1024> midiQueue_;
    std::array<MidiEvent, 1024> queuedMidi_{};
    uint32_t queuedMidiCount_{0};
    SpscQueue<ParamChange, 512> paramIn_;
    SpscQueue<ParamChange, 2048> paramOut_;
    InputEventList mainEvents_;
    std::vector<Observer *> observers_;

    std::atomic<bool> callbackRequested_{false};
    std::atomic<bool> restartRequested_{false};
    std::atomic<bool> flushRequested_{false};
    std::function<void()> restartHandler_;
    GuiHandler *guiHandler_{nullptr};
    std::set<MainLoop::TimerId> timers_;
    std::set<int> fds_;
    std::unique_ptr<embedded::EmbeddedHost> embedded_;
    // posted work checks this so it never reaches a destroyed instance
    std::shared_ptr<int> alive_{std::make_shared<int>(0)};
};

} // namespace deh

#endif // DEH_CORE_PLUGIN_INSTANCE_H

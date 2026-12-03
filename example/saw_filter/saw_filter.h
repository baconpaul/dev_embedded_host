#ifndef SAW_FILTER_SAW_FILTER_H
#define SAW_FILTER_SAW_FILTER_H

#include "dsp.h"
#include "params.h"
#include "queue.h"
#include "render.h"

#include <clap/clap.h>

#include "clap/ext/draft/embedded-hardware.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

namespace sawfilter
{

extern const clap_plugin_descriptor_t kDescriptor;
extern const clap_plugin_embedded_hardware_t kEmbeddedExtension;
const clap_plugin_t *createPlugin(const clap_host_t *host);

class Gui;

// a param change between the main and audio threads; Set carries no gesture to the host
struct Edit
{
    enum Kind : uint8_t
    {
        Begin,
        Value,
        End,
        Set
    };
    Kind kind{Set};
    clap_id id{CLAP_INVALID_ID};
    double value{0};
};

struct Element
{
    clap_id id{CLAP_INVALID_ID};
    clap_id panel{CLAP_INVALID_ID};
    bool valid() const { return id != CLAP_INVALID_ID; }
    bool is(clap_id e) const { return valid() && id == e; }
};

enum Face
{
    kSouth,
    kEast,
    kWest,
    kNorth,
    kFaces
};

// what the plugin uses of the device, found by role and kind
struct Hardware
{
    Element dpad[4]; // up, down, left, right
    Element face[kFaces];
    Element start, select, menu, l1, r1;
    Element encoder, encoderPush;
    Element stickL, stickR, stickLClick, stickRClick;
    // the selected param's value: the encoder's ring, else the right stick's
    Element ring;
    // the left stick's ring, which shows where it is pushed
    Element stickRing;
    Element statusLed, screen, rumble;
    uint32_t ringPixels{0}, stickRingPixels{0};
};

struct SawFilter
{
    explicit SawFilter(const clap_host_t *host);
    ~SawFilter();

    clap_plugin_t plugin{};
    const clap_host_t *host;
    const clap_host_params_t *hostParams{nullptr};
    const clap_host_log_t *hostLog{nullptr};
    const clap_host_timer_support_t *hostTimer{nullptr};
    const clap_host_posix_fd_support_t *hostFd{nullptr};

    // [main-thread] the params as the gui, the display and the host's main thread see them
    Values mainValues{defaultValues()};
    void beginEdit(int index);
    void edit(int index, double value);
    void endEdit(int index);
    // begin, value and end at once, for a button or an encoder step
    void editOnce(int index, double value);
    void drainToMain();
    void valueChangedOnMain(int index);
    void log(clap_log_severity s, const char *msg) const;

    // [thread-safe] what the audio thread last measured
    float level() const { return level_.load(std::memory_order_relaxed); }
    std::array<uint64_t, 2> heldKeys() const;
    void copyScope(std::array<float, kScopeSamples> &out) const;

    // core, in plugin.cpp
    bool init();
    bool activate(double sampleRate, uint32_t minFrames, uint32_t maxFrames);
    void deactivate();
    void reset();
    clap_process_status process(const clap_process_t *p);
    const void *extension(const char *id) const;
    void onMainThread();
    void flush(const clap_input_events_t *in, const clap_output_events_t *out);
    bool saveState(const clap_ostream_t *stream);
    bool loadState(const clap_istream_t *stream);
    void handleEvent(const clap_event_header_t *ev, bool notes);
    void drainToAudio(const clap_output_events_t *out);
    void requestFlush() const;
    void measure(const float *samples, uint32_t frames);

    bool active{false};
    double sampleRate{48000};
    Synth synth;
    // [audio-thread], or the main thread while inactive
    Values audioValues{defaultValues()};
    bool hostChangedParams{false};
    Queue<Edit, 512> toAudio;
    Queue<Edit, 512> toMain;

    std::atomic<float> level_{0};
    float levelState_{0};
    std::array<std::atomic<float>, 1024> scope_{};
    std::atomic<uint32_t> scopePos_{0};
    uint32_t scopeDecimate_{0};
    std::array<std::atomic<uint64_t>, 2> held_{};

    std::unique_ptr<Gui> gui;

    // the embedded hardware side, in embedded.cpp
    void initHardware();
    void readHardware();
    const Element *findElement(clap_id id) const;
    uint32_t inputRouting(clap_id element, uint16_t type) const;
    uint32_t outputRouting(clap_id element, uint16_t type) const;
    void processMainThread(const clap_input_events_t *in, const clap_output_events_t *out);
    void handleMainHardwareEvent(const clap_event_header_t *ev);
    void sendLights(const clap_output_events_t *out);
    bool displayOpen(clap_id display, const clap_embedded_hardware_display_config_t *config);
    uint32_t displayRender(clap_id display, const clap_embedded_hardware_frame_t *frame);
    void suspend();
    void resume();
    DisplayState displayState() const;
    bool panelFocused(clap_id panel) const;
    void setPanelFocus(clap_id panel, bool focused);
    void selectParam(int delta);
    void nudgeSelected(double normalisedDelta);
    void rightStickMoved(double x, double y);
    void requestFrame();
    void requestMainThread();
    void updateDisplayLive();
    // [audio-thread]
    void handleAudioHardwareEvent(const clap_event_header_t *ev);
    void audioHardwareOutputs(const clap_output_events_t *out);
    void afterAudioBlock();

    bool hwPresent{false};
    uint16_t hwSpace{UINT16_MAX};
    const clap_host_embedded_hardware_t *hostHw{nullptr};
    // [main-thread]
    Hardware hw;
    int selected{0};
    // all the lights, or just the ring for the selected param
    bool lightsDirty{true};
    bool ringDirty{false};
    bool stickRingDirty{false};
    bool statusLit{false};
    bool inMainThreadCall{false};
    bool displayIsOpen{false}, displayVisible{false}, suspended{false};
    uint32_t displayWidth{0}, displayHeight{0};
    // panels told apart from the rest by a FOCUS of their own
    std::array<std::pair<clap_id, bool>, 16> focus{};
    size_t focusCount{0};
    bool focusDefault{true};
    // x, y of each stick as the main thread last heard
    std::array<float, 2> stickL{}, stickR{};
    // a right stick flick acts once, then waits for the stick to come back
    bool flickX{false}, flickY{false};
    // read by the audio thread
    std::array<std::atomic<clap_id>, kFaces> faceIds{};
    std::array<std::atomic<clap_id>, kFaces> facePanels{};
    std::atomic<clap_id> rumbleId{CLAP_INVALID_ID};
    std::atomic<clap_id> rumblePanel{CLAP_INVALID_ID};
    std::atomic<clap_id> stickLId{CLAP_INVALID_ID};
    std::atomic<clap_id> stickLPanel{CLAP_INVALID_ID};
    std::atomic<clap_id> screenId{CLAP_INVALID_ID};
    std::atomic<bool> displayLive{false};
    std::atomic<bool> rumblePending{false};
    std::atomic<bool> outputsStarted{false};
    std::atomic<int> octave{0};
    // [audio-thread]
    std::array<int, kFaces> faceKey{-1, -1, -1, -1};
    bool audioFocus{true};
    std::array<uint64_t, 2> lastHeld{};
};

} // namespace sawfilter

#endif // SAW_FILTER_SAW_FILTER_H

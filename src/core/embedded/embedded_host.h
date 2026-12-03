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

#ifndef DEH_CORE_EMBEDDED_EMBEDDED_HOST_H
#define DEH_CORE_EMBEDDED_EMBEDDED_HOST_H

#include "byte_queue.h"
#include "device.h"

#include "core/event_list.h"
#include "core/platform.h"
#include "core/spsc_queue.h"

#include <clap/clap.h>
#include <clap/ext/event-registry.h>

#include <clap/ext/draft/embedded-hardware.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace deh::embedded
{

// the space the event registry hands out for CLAP_EXT_EMBEDDED_HARDWARE
constexpr uint16_t kSpaceId = 0x0e48;

// any input-side event of the extension, as it travels to a thread
union InputEvent
{
    clap_event_header_t header;
    clap_embedded_hardware_event_button_t button;
    clap_embedded_hardware_event_switch_t switch_;
    clap_embedded_hardware_event_value_t value;
    clap_embedded_hardware_event_delta_t delta;
    clap_embedded_hardware_event_touch_t touch;
    clap_embedded_hardware_event_axis_t axis;
    clap_embedded_hardware_event_touch_point_t touchPoint;
    clap_embedded_hardware_event_reset_t reset;
    clap_embedded_hardware_event_focus_t focus;
};

enum class Thread : uint8_t
{
    Process,
    Main
};

// what the host noticed about the plugin's use of the extension; main thread
struct Diagnostics
{
    // a null function in the plugin side, which is then ignored
    uint32_t incompleteExtension{0};
    uint32_t routingBadFlags{0};
    uint32_t outputsBeforeDelivery{0};
    uint32_t invalidOutputs{0};
    uint32_t pixelsSizeMismatch{0};
    uint32_t unknownElements{0};
    uint32_t unroutedOutputs{0};
    uint32_t refusedOutputs{0};
    // legal but without effect: pixels past the end, text for a claimed display, ...
    uint32_t ignoredOutputs{0};
    uint32_t acceptedOutputs{0};
    uint32_t setPixelsRejected{0};
    uint32_t setPixelsBeforeDelivery{0};
    uint32_t badFrameRequests{0};
    uint32_t badPreferredApi{0};
    // get_element_detail or get_input_state with too little room
    uint32_t badQueries{0};
    uint32_t badRenderResult{0};
    uint32_t badDamage{0};
    uint32_t guardViolations{0};
    uint32_t renders{0};
    // FAILED, or not a render result
    uint32_t rendersKept{0};
    uint32_t rendersUnchanged{0};
    // RENDERED with damage listed
    uint32_t rendersDamaged{0};
    uint32_t offMainThread{0};
    uint32_t reentrantCalls{0};
    uint32_t mainThreadCalls{0};
    uint32_t requestsBeforeDelivery{0};
    // self checks: the host must keep these at 0
    uint32_t eventsBeforeOptIn{0};
    uint32_t routingBeforeOptIn{0};
    // a device bigger than the audio thread's fixed snapshot
    uint32_t hostLimits{0};
    // the first few, as text
    std::vector<std::string> problems;
};

class EmbeddedHost;
// the embedded host behind a clap_host_t; defined by whoever owns the clap_host_t
EmbeddedHost *embeddedHostOf(const clap_host_t *host);

// the host side of clap.embedded-hardware for one plugin instance
class EmbeddedHost
{
  public:
    // what a view hears, on the main thread
    class Listener
    {
      public:
        virtual ~Listener() = default;
        // lights, rumble or text changed
        virtual void outputsChanged() {}
        virtual void displayPresented(clap_id display) {}
        virtual void focusChanged(clap_id panel, bool focused) {}
        virtual void quitRequested(const std::string &reason) {}
    };

    // what the UI reads of a display
    struct DisplayView
    {
        clap_id id{CLAP_INVALID_ID};
        // the plugin draws it; otherwise the host shows text lines or a legend
        bool claimed{false};
        bool visible{false};
        // the plugin's canvas, which the UI scales to the display
        uint32_t width{0}, height{0};
        // width * height XRGB8888, tight; null until a frame is presented
        const uint32_t *pixels{nullptr};
        uint64_t frames{0};
        // what the plugin answered when the display was offered
        bool offered{false};
        std::string preferredApi;
    };

    EmbeddedHost(MainLoop &loop, Device device);
    ~EmbeddedHost();

    EmbeddedHost(const EmbeddedHost &) = delete;
    EmbeddedHost &operator=(const EmbeddedHost &) = delete;

    // what clap_host_t.get_extension returns for the registry and the extension
    const void *extension(const char *id) const;

    // [main] lifecycle, from the plugin instance
    void beforeCreate();
    void afterInit(const clap_plugin_t *plugin);
    void beforeDestroy();
    // [main] suspend(), then the caller stops processing, then suspendEnd()
    void suspendBegin();
    void suspendEnd();
    // [main] resume(), then resumeEnd(), then the caller restarts processing
    void resumeBegin();
    void resumeEnd();
    bool suspended() const { return suspended_; }

    // [audio] at the start of each process block
    void audioBlockStart(InputEventList &in, bool firstAfterStart);
    // [audio] an event from process()'s out_events in this space; false when refused
    bool audioOutput(const clap_event_header_t *ev);

    // [main] delivers main thread events, takes outputs, does deferred work; called often
    void idle();
    // [main] one display refresh: renders requested frames, ends rumble; 60 Hz
    void tick();

    // [main] the UI's inputs; each becomes a live event where the plugin routed it
    bool press(clap_id element, bool down, double velocity = 1.0);
    bool encoderDelta(clap_id element, int32_t steps);
    bool setValue(clap_id element, double value);
    bool setAxes(clap_id element, double x, double y, double z = 0);
    // the host's own overlay in front of the main panel, taking its inputs and focus
    void menuOpen(bool open);
    bool menuIsOpen() const { return menuOpen_; }
    // [main] whether a view shows the displays; hidden ones are not rendered
    void setShown(bool shown);
    bool shown() const { return shown_; }

    // [main] reads for views
    const Device &device() const { return device_; }
    const InputState *inputState(clap_id element) const;
    // the plugin asked for the space and init() has returned
    bool optedIn() const { return delivering_; }
    bool hasPluginSide() const { return ext_ != nullptr; }
    bool panelFocused(clap_id panel) const;
    uint32_t inputRouting(clap_id element, uint16_t type) const;
    uint32_t outputRouting(clap_id element, uint16_t type) const;
    // whether the plugin drives this output now, rather than the host
    bool pluginOwns(clap_id element) const;
    // the colours shown now: the plugin's, the host's own, or off while suspended
    bool shownPixels(clap_id element, std::vector<clap_color_t> &out) const;
    // 0 when still
    double rumbleIntensity(clap_id element) const;
    // the lines of a display the host draws, empty when none
    std::vector<std::string> textLines(clap_id display) const;
    bool display(clap_id id, DisplayView &out) const;
    std::vector<clap_id> displayIds() const;

    const Diagnostics &diagnostics() const;
    // counts of what reached each thread, for self checks
    uint32_t resetsSent(Thread t) const;
    uint32_t eventsSent(Thread t) const;
    void setLogProblems(bool on) { logProblems_ = on; }

    void addListener(Listener *l);
    void removeListener(Listener *l);

    // now on the clock timestamp_ns uses, not advancing while suspended; any thread
    uint64_t nowNs() const;
    // tests step time by hand; set before the plugin is created, never changed while it runs
    void setClockForTest(uint64_t (*clock)()) { testClock_ = clock; }

  private:
    uint64_t rawClock() const;

    struct AudioItem
    {
        uint64_t seq;
        InputEvent ev;
    };
    static constexpr size_t kMaxReplay = 64;
    static constexpr size_t kMaxPanels = 8;
    struct AudioSnapshot
    {
        uint64_t seq{0};
        uint32_t count{0};
        std::array<InputEvent, kMaxReplay> events{};
        uint32_t unfocusedCount{0};
        std::array<clap_id, kMaxPanels> unfocused{};
    };
    struct Display;
    struct OffMain
    {
        std::atomic<const char *> name{nullptr};
        std::atomic<uint32_t> count{0};
        uint32_t reported{0};
    };
    // input types 0..7 and output types 16..18
    using InRoute = std::array<uint8_t, 8>;
    using OutRoute = std::array<uint8_t, 3>;

    static EmbeddedHost *from(const clap_host_t *h);
    bool checkMain(const char *what);
    void problem(uint32_t &counter, const char *fmt, ...);
    template <typename Fn> void notify(Fn &&fn);
    struct PluginCall;

    void resetState();
    void checkCapacity();
    void startDelivery();
    void askRouting();
    void offerDisplays();
    void closeDisplays();
    void render(Display &d);
    Display *displayFor(clap_id id) const;
    void setDisplaysVisible(bool visible);

    InputEvent stamp(uint16_t type, uint32_t size, bool live) const;
    void deliver(int index, const InputEvent &ev);
    void toAudio(const InputEvent &ev);
    void queueReset(Thread t, clap_id panel, bool replay);
    void queueFocus(Thread t, clap_id panel, bool focused);
    void replay(Thread t, clap_id panel, uint64_t now,
                const std::function<void(const InputEvent &)> &emit) const;
    // the event of this type which states where an input is now, not live
    bool stateEvent(size_t index, uint16_t type, uint64_t now, InputEvent &ev) const;
    void publishSnapshot();
    void deliverMain();
    void finishInput();
    // delivers the input's new state as a live event; velocity for a BUTTON
    void inputChanged(size_t index, uint16_t type, double velocity = 1.0);
    void schedulePump();
    void syncCounters() const;
    clap_id menuPanel() const;
    bool ownsIndex(size_t index) const;

    bool validateOutput(const clap_event_header_t *ev, Thread from);
    void applyPixels(size_t index, uint32_t first, uint64_t count, const clap_color_t *colors,
                     bool fill);
    void clearOutputs(size_t index);
    // a plugin without the plugin side takes an output with its first event to it
    void takeOver(size_t index);
    void stopRumble();

    static uint32_t hostCountDevices(const clap_host_t *h);
    static bool hostGetDevice(const clap_host_t *h, uint32_t index,
                              clap_embedded_hardware_device_info_t *i);
    static uint32_t hostCountPanels(const clap_host_t *h, clap_id device);
    static bool hostGetPanel(const clap_host_t *h, clap_id device, uint32_t index,
                             clap_embedded_hardware_panel_info_t *p);
    static uint32_t hostCountElements(const clap_host_t *h, clap_id panel);
    static bool hostGetElement(const clap_host_t *h, clap_id panel, uint32_t index,
                               clap_embedded_hardware_element_info_t *e);
    static bool hostGetElementDetail(const clap_host_t *h, clap_id element, uint32_t type,
                                     clap_embedded_hardware_detail_header_t *detail,
                                     uint32_t capacity);
    static bool hostGetInputState(const clap_host_t *h, clap_id element, uint16_t type,
                                  clap_event_header_t *state, uint32_t capacity);
    static void hostRoutingChanged(const clap_host_t *h);
    static void hostRequestProcessMainThread(const clap_host_t *h);
    static uint64_t hostGetTimeNs(const clap_host_t *h);
    static bool hostSetPixels(const clap_host_t *h, clap_id id, uint32_t first, uint32_t count,
                              const clap_color_t *colors);
    static void hostDisplayRequestFrame(const clap_host_t *h, clap_id id);
    static void hostRequestQuit(const clap_host_t *h, const char *reason);
    static int32_t hostGetProperty(const clap_host_t *h, clap_id panel, const char *key,
                                   char *value, uint32_t capacity);
    static bool hostDisplayIsApiSupported(const clap_host_t *h, clap_id id, const char *api);
    static bool hostQuerySpace(const clap_host_t *h, const char *name, uint16_t *space);

    MainLoop &loop_;
    Device device_;
    InputStates inputs_;

    const clap_plugin_t *plugin_{nullptr};
    const clap_plugin_embedded_hardware_t *ext_{nullptr};

    bool queried_{false};
    bool initReturned_{false};
    bool delivering_{false};
    bool startPending_{false};
    bool routingPending_{false};
    bool quitPending_{false};
    std::string quitReason_;
    bool suspended_{false};
    bool resuming_{false};
    bool menuOpen_{false};
    bool shown_{true};

    std::vector<InRoute> inRoute_;
    std::vector<OutRoute> outRoute_;
    // by element index: the plugin drives the output, not the host
    std::vector<uint8_t> owned_;
    // per panel
    std::vector<uint8_t> focused_;
    std::vector<uint8_t> taken_;

    std::atomic<bool> audioEnabled_{false};
    std::atomic<bool> audioResetPending_{false};
    uint64_t seq_{0};
    bool snapshotDirty_{false};
    bool overflowed_{false};
    SpscQueue<AudioItem, 1024> toAudio_;
    TripleBuffer<AudioSnapshot> snapshot_;
    SpscByteQueue<65536> fromAudio_;
    std::vector<uint8_t> popped_;
    std::atomic<uint32_t> audioRefused_{0};
    std::atomic<uint32_t> audioResets_{0};
    std::atomic<uint32_t> audioEvents_{0};

    std::vector<InputEvent> pendingMain_;
    std::atomic<bool> mainRequested_{false};
    std::unique_ptr<InputEventList> mainIn_;
    uint32_t mainResets_{0};
    uint32_t mainEvents_{0};
    int callDepth_{0};
    bool postScheduled_{false};

    // the plugin's latest outputs, by element index
    std::vector<std::vector<clap_color_t>> pixels_;
    struct Rumble
    {
        double intensity{0};
        uint64_t until{0};
    };
    std::vector<Rumble> rumble_;
    std::vector<std::vector<std::string>> text_;
    std::vector<std::unique_ptr<Display>> displays_;
    MainLoop::TimerId tickTimer_{0};
    bool outputsDirty_{false};

    std::vector<Listener *> listeners_;
    mutable Diagnostics diag_;
    bool logProblems_{true};
    uint32_t logged_{0};
    std::atomic<uint32_t> offMain_{0};
    std::array<OffMain, 32> offMainBy_{};
    std::atomic<uint32_t> badFrameRequests_{0};
    std::atomic<uint32_t> earlyRequests_{0};
    uint32_t reportedBadFrames_{0}, reportedRefused_{0};

    // frozen time with kFrozen set, else rawClock() minus this is now; one word, never torn
    std::atomic<uint64_t> clock_{0};
    uint64_t (*testClock_)(){nullptr};
    std::shared_ptr<int> alive_{std::make_shared<int>(0)};
};

} // namespace deh::embedded

#endif // DEH_CORE_EMBEDDED_EMBEDDED_HOST_H

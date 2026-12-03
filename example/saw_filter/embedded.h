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

#ifndef SAW_FILTER_EMBEDDED_H
#define SAW_FILTER_EMBEDDED_H

#include "dsp.h"
#include "render.h"

#include <clap/clap.h>
#include <clap/ext/draft/embedded-hardware.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <utility>

namespace sawfilter
{

class SawFilter;

extern const clap_plugin_embedded_hardware_t kEmbeddedExtension;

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
struct Controls
{
    Element dpad[4]; // up, down, left, right
    Element face[kFaces];
    Element start, select, l1, r1;
    Element encoder, encoderPush;
    Element stickL, stickR, stickLClick, stickRClick;
    // the selected param's value: the encoder's ring, else the right stick's
    Element valueRing;
    // the left stick's ring, which shows where it is pushed
    Element stickRing;
    Element statusLed, screen, rumble;
    uint32_t valueRingPixels{0}, stickRingPixels{0};
    // degrees clockwise from 12 o'clock to the stick ring's first pixel, and on to its last
    double stickRingStart{0}, stickRingSweep{0};
};

// what process() needs of the hardware
struct HardwareAudio
{
    HardwareAudio();

    // [main-thread] writes these before and while processing, [audio-thread] reads them
    uint16_t space{UINT16_MAX};
    const clap_host_t *host{nullptr};
    const clap_host_embedded_hardware_t *hostHw{nullptr};
    std::array<std::atomic<clap_id>, kFaces> faceIds{}, facePanels{};
    std::atomic<clap_id> stickL{CLAP_INVALID_ID}, stickLPanel{CLAP_INVALID_ID};
    std::atomic<clap_id> screen{CLAP_INVALID_ID};
    std::atomic<int> octave{0};
    std::atomic<bool> displayLive{false};
    // the first RESET on either thread starts delivery
    std::atomic<bool> outputsStarted{false};

    // [audio-thread]; false for an event not in our space
    bool handleEvent(const clap_event_header_t *ev, Synth &synth);
    void afterBlock(const std::array<uint64_t, 2> &held);
    // activate and reset: nothing is held
    void restart();

  private:
    std::array<int, kFaces> faceKey_{-1, -1, -1, -1};
    std::array<uint64_t, 2> lastHeld_{};
};

// the plugin on a device: the d-pad, encoder and sticks edit, the lights and the screen show
class HardwareUi
{
  public:
    explicit HardwareUi(SawFilter &plugin);

    // [main-thread]
    void init();
    bool present() const { return hostHw_ != nullptr; }
    int selected() const { return selected_; }
    int octave() const { return audio_.octave.load(); }
    void valueChanged(int index);

    // [main-thread] clap.embedded-hardware
    uint32_t inputRouting(clap_id element, uint16_t type) const;
    uint32_t outputRouting(clap_id element, uint16_t type) const;
    void processMainThread(const clap_input_events_t *in, const clap_output_events_t *out);
    void hardwareChanged();
    bool displayPreferredApi(clap_id display, const char **api) const;
    bool displayOpen(clap_id display, const clap_embedded_hardware_display_config_t *config);
    void displaySetVisible(clap_id display, bool visible);
    uint32_t displayRender(clap_id display, const clap_embedded_hardware_frame_t *frame);
    void displayClose(clap_id display);
    void suspend();
    void resume();

    HardwareAudio &audio() { return audio_; }

  private:
    void readHardware();
    void handleEvent(const clap_event_header_t *ev, const clap_output_events_t *out);
    void buttonPressed(clap_id id, const clap_output_events_t *out);
    void rumble(const clap_output_events_t *out);
    void sendLights(const clap_output_events_t *out);
    bool panelFocused(clap_id panel) const;
    void setPanelFocus(clap_id panel, bool focused);
    void updateDisplayLive();
    void requestFrame();
    void requestMainThread();
    void selectParam(int delta);
    void nudgeSelected(double normalisedDelta);
    void rightStickMoved(double x, double y);
    DisplayState displayState() const;

    SawFilter &plugin_;
    const clap_host_t *host_{nullptr};
    const clap_host_embedded_hardware_t *hostHw_{nullptr};
    uint16_t space_{UINT16_MAX};
    HardwareAudio audio_;
    Controls hw_;
    int selected_{0};
    bool inMainThreadCall_{false};
    bool suspended_{false};

    // every light again, after a RESET or resume; each light's own flag survives a lost focus
    bool allLightsDirty_{true};
    bool valueRingDirty_{false}, stickRingDirty_{false}, statusDirty_{false};
    bool statusLit_{false};

    // panels told apart from the rest by a FOCUS of their own
    std::array<std::pair<clap_id, bool>, 16> focus_{};
    size_t focusCount_{0};
    bool focusDefault_{true};

    // x, y of each stick, as the main thread last heard
    std::array<float, 2> stickLPos_{}, stickRPos_{};
    // a right stick flick acts once, then waits for the stick to come back
    bool flickX_{false}, flickY_{false};

    bool displayOpen_{false}, displayVisible_{false};
    // what the last RENDERED frame showed, to work out what changed since
    DisplayState painted_;
    bool havePainted_{false};
    uint32_t paintedWidth_{0}, paintedHeight_{0};
};

} // namespace sawfilter

#endif // SAW_FILTER_EMBEDDED_H

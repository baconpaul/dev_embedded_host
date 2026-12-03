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

#include "saw_filter.h"

#include <clap/ext/event-registry.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <vector>

namespace sawfilter
{

namespace
{
constexpr int kBaseKey = 60;
// root, third, fifth and octave on south, east, west and north
constexpr int kFaceOffsets[kFaces] = {0, 4, 7, 12};
constexpr double kRumbleIntensity = 0.6;
constexpr uint32_t kRumbleMs = 120;
constexpr double kDpadStep = 0.02;
constexpr double kEncoderStep = 0.01;
constexpr uint32_t kMaxRingPixels = 64;
// the left stick's full throw
constexpr double kBendSemitones = 2;
constexpr double kSweepOctaves = 2;
// a right stick flick past this acts; it must come back inside the second to act again
constexpr double kFlickOn = 0.6;
constexpr double kFlickOff = 0.3;
constexpr double kFlickStep = 0.1;
// the left stick's ring at rest, and how far pushing lifts the light it points at
constexpr uint8_t kStickRingRest = 70;
constexpr double kStickRingLift = 185;
// a one light value ring is never quite dark
constexpr double kValueFloor = 60;
constexpr double kPi = 3.14159265358979323846;

HardwareUi &ui(const clap_plugin_t *p)
{
    return SawFilter::from(p)->hardware();
}

template <typename T> const T *eventAs(const clap_event_header_t *ev)
{
    return ev->size >= sizeof(T) ? reinterpret_cast<const T *>(ev) : nullptr;
}

// a RESET or FOCUS for every panel names none
bool coversPanel(clap_id eventPanel, clap_id panel)
{
    return eventPanel == CLAP_INVALID_ID || eventPanel == panel;
}

clap_color_t colour(deh::Color c, uint8_t alpha)
{
    return {alpha, (uint8_t)deh::red(c), (uint8_t)deh::green(c), (uint8_t)deh::blue(c)};
}

// fully saturated, hue 0..1 round the wheel from red
clap_color_t rainbow(double hue, uint8_t alpha)
{
    auto channel = [hue](double offset) {
        double v = std::abs(std::fmod(hue * 6 + offset, 6.0) - 3.0) - 1.0;
        return (uint8_t)std::lround(255 * std::clamp(v, 0.0, 1.0));
    };
    return {alpha, channel(0), channel(4), channel(2)};
}

// an angle clockwise from 12 o'clock as a hue, red at the top
double hueAt(double radians)
{
    double turns = radians / (2 * kPi);
    return turns - std::floor(turns);
}

// a PIXELS event with room for its colours behind it
struct PixelsEvent
{
    clap_embedded_hardware_event_pixels_t ev;
    clap_color_t colours[kMaxRingPixels];

    PixelsEvent(uint16_t space, clap_id element, uint32_t count, uint32_t mode) : ev{}, colours{}
    {
        bool fill = mode == CLAP_EMBEDDED_HARDWARE_PIXELS_FILL;
        ev.header.size = CLAP_EMBEDDED_HARDWARE_PIXELS_SIZE(fill ? 1 : count);
        ev.header.space_id = space;
        ev.header.type = CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS;
        ev.element_id = element;
        ev.first = 0;
        ev.count = count;
        ev.mode = mode;
    }
};
static_assert(offsetof(PixelsEvent, colours) == sizeof(clap_embedded_hardware_event_pixels_t));
} // namespace

HardwareAudio::HardwareAudio()
{
    for (auto &f : faceIds)
        f = CLAP_INVALID_ID;
    for (auto &f : facePanels)
        f = CLAP_INVALID_ID;
}

bool HardwareAudio::handleEvent(const clap_event_header_t *ev, Synth &synth)
{
    if (!hostHw || ev->space_id != space)
        return false;
    switch (ev->type) {
    case CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON: {
        auto *b = eventAs<clap_embedded_hardware_event_button_t>(ev);
        if (!b || b->element_id == CLAP_INVALID_ID)
            break;
        for (int f = 0; f < kFaces; ++f) {
            if (faceIds[(size_t)f] != b->element_id)
                continue;
            // the face is the note id, so a release finds its own note after the octave moved
            auto &key = faceKey_[(size_t)f];
            if (key >= 0)
                synth.release(f, -1, Synth::kInternalChannel, (int16_t)key);
            key = -1;
            if (b->pressed) {
                key = std::clamp(kBaseKey + 12 * octave.load() + kFaceOffsets[f], 0, 127);
                double v = b->velocity > 0 ? std::min(b->velocity, 1.0) : 1.0;
                synth.noteOn(key, v, f, 0, Synth::kInternalChannel);
            }
        }
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_AXIS: {
        auto *a = eventAs<clap_embedded_hardware_event_axis_t>(ev);
        auto id = stickL.load();
        if (!a || a->axis_count < 2 || id == CLAP_INVALID_ID || a->element_id != id)
            break;
        synth.setBend(a->values[0] * kBendSemitones);
        synth.setCutoffOffset(a->values[1] * kSweepOctaves);
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_RESET: {
        auto *r = eventAs<clap_embedded_hardware_event_reset_t>(ev);
        if (!r)
            break;
        if (coversPanel(r->panel_id, stickLPanel)) {
            synth.setBend(0);
            synth.setCutoffOffset(0);
        }
        for (int f = 0; f < kFaces; ++f) {
            auto &key = faceKey_[(size_t)f];
            if (key < 0 || !coversPanel(r->panel_id, facePanels[(size_t)f]))
                continue;
            synth.release(f, -1, Synth::kInternalChannel, (int16_t)key);
            key = -1;
        }
        // delivery has started: the main thread sends the first state of the lights
        if (!outputsStarted.exchange(true))
            hostHw->request_process_main_thread(host);
        break;
    }
    default:
        break;
    }
    return true;
}

void HardwareAudio::afterBlock(const std::array<uint64_t, 2> &held)
{
    if (!hostHw || held == lastHeld_)
        return;
    bool was = lastHeld_[0] || lastHeld_[1];
    bool now = held[0] || held[1];
    lastHeld_ = held;
    // the status light shows whether anything is held
    if (was != now && outputsStarted)
        hostHw->request_process_main_thread(host);
    if (displayLive)
        hostHw->display_request_frame(host, screen.load());
}

void HardwareAudio::restart()
{
    faceKey_.fill(-1);
    lastHeld_ = {};
}

HardwareUi::HardwareUi(SawFilter &plugin) : plugin_(plugin) {}

void HardwareUi::init()
{
    auto *host = plugin_.host();
    auto *eh = static_cast<const clap_host_embedded_hardware_t *>(
        host->get_extension(host, CLAP_EXT_EMBEDDED_HARDWARE));
    auto *reg = static_cast<const clap_host_event_registry_t *>(
        host->get_extension(host, CLAP_EXT_EVENT_REGISTRY));
    // asking for the space is the opt in, so only ask a host which has the extension
    uint16_t space = UINT16_MAX;
    if (!eh || !reg || !reg->query(host, CLAP_EXT_EMBEDDED_HARDWARE, &space))
        return;
    host_ = host;
    hostHw_ = eh;
    space_ = space;
    audio_.host = host;
    audio_.hostHw = eh;
    audio_.space = space;
    readHardware();
}

void HardwareUi::readHardware()
{
    hw_ = Controls{};
    // every element of every device, which this plugin treats as one set of controls
    std::vector<clap_embedded_hardware_element_info_t> elements;
    uint32_t devices = hostHw_->count_devices(host_);
    for (uint32_t d = 0; d < devices; ++d) {
        clap_embedded_hardware_device_info_t device{};
        if (!hostHw_->get_device(host_, d, &device))
            continue;
        uint32_t panels = hostHw_->count_panels(host_, device.id);
        for (uint32_t p = 0; p < panels; ++p) {
            clap_embedded_hardware_panel_info_t panel{};
            if (!hostHw_->get_panel(host_, device.id, p, &panel))
                continue;
            uint32_t n = hostHw_->count_elements(host_, panel.id);
            for (uint32_t i = 0; i < n; ++i) {
                clap_embedded_hardware_element_info_t info{};
                if (hostHw_->get_element(host_, panel.id, i, &info))
                    elements.push_back(info);
            }
        }
    }
    auto take = [](Element &e, const clap_embedded_hardware_element_info_t &info) {
        if (!e.valid())
            e = {info.id, info.panel_id};
    };
    auto axisCount = [this](clap_id id) {
        clap_embedded_hardware_detail_axes_t a{};
        return hostHw_->get_element_detail(host_, id, CLAP_EMBEDDED_HARDWARE_DETAIL_AXES, &a.header,
                                           sizeof(a))
                   ? a.axis_count
                   : 0u;
    };
    auto graphic = [this](clap_id id) {
        clap_embedded_hardware_detail_display_t d{};
        return hostHw_->get_element_detail(host_, id, CLAP_EMBEDDED_HARDWARE_DETAIL_DISPLAY,
                                           &d.header, sizeof(d)) &&
               d.display_kind == CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC;
    };
    auto light = [this](clap_id id) {
        clap_embedded_hardware_detail_light_t l{};
        if (!hostHw_->get_element_detail(host_, id, CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT, &l.header,
                                         sizeof(l)))
            l = {};
        return l;
    };

    bool pushable = false;
    for (auto &e : elements) {
        if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_BUTTON) {
            switch (e.role) {
            case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_UP:
                take(hw_.dpad[0], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_DOWN:
                take(hw_.dpad[1], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_LEFT:
                take(hw_.dpad[2], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_RIGHT:
                take(hw_.dpad[3], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_SOUTH:
                take(hw_.face[kSouth], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_EAST:
                take(hw_.face[kEast], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_WEST:
                take(hw_.face[kWest], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_NORTH:
                take(hw_.face[kNorth], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_START:
                take(hw_.start, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_SELECT:
                take(hw_.select, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_L1:
                take(hw_.l1, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_R1:
                take(hw_.r1, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L_CLICK:
                take(hw_.stickLClick, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_STICK_R_CLICK:
                take(hw_.stickRClick, e);
                break;
            default:
                break;
            }
        } else if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_STICK && axisCount(e.id) >= 2) {
            if (e.role == CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L)
                take(hw_.stickL, e);
            else if (e.role == CLAP_EMBEDDED_HARDWARE_INPUT_STICK_R)
                take(hw_.stickR, e);
        } else if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_ENCODER) {
            // encoders have no role; the first with a push switch wins
            bool p = e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_PUSHABLE;
            if (!hw_.encoder.valid() || (p && !pushable)) {
                hw_.encoder = {e.id, e.panel_id};
                pushable = p;
            }
        } else if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_LED &&
                   e.role == CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STATUS) {
            take(hw_.statusLed, e);
        } else if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY &&
                   e.role == CLAP_EMBEDDED_HARDWARE_OUTPUT_SCREEN && graphic(e.id)) {
            take(hw_.screen, e);
        } else if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE &&
                   e.role == CLAP_EMBEDDED_HARDWARE_OUTPUT_RUMBLE) {
            take(hw_.rumble, e);
        }
    }
    for (auto &e : elements)
        if (hw_.encoder.valid() && e.parent_id == hw_.encoder.id &&
            e.kind == CLAP_EMBEDDED_HARDWARE_KIND_BUTTON)
            take(hw_.encoderPush, e);

    auto ringOf = [&](const Element &parent, Element &ring,
                      clap_embedded_hardware_detail_light_t &detail) {
        if (!parent.valid() || ring.valid())
            return;
        for (auto &e : elements)
            if (e.parent_id == parent.id && e.kind == CLAP_EMBEDDED_HARDWARE_KIND_LED_RING) {
                take(ring, e);
                detail = light(e.id);
                return;
            }
    };
    clap_embedded_hardware_detail_light_t valueLight{}, stickLight{};
    ringOf(hw_.encoder, hw_.valueRing, valueLight);
    ringOf(hw_.stickR, hw_.valueRing, valueLight);
    ringOf(hw_.stickL, hw_.stickRing, stickLight);
    hw_.valueRingPixels = valueLight.pixel_count;
    hw_.stickRingPixels = stickLight.pixel_count;
    hw_.stickRingStart = stickLight.arc_start_deg;
    hw_.stickRingSweep = stickLight.arc_sweep_deg;

    for (int f = 0; f < kFaces; ++f) {
        audio_.faceIds[(size_t)f] = hw_.face[f].id;
        audio_.facePanels[(size_t)f] = hw_.face[f].panel;
    }
    audio_.stickL = hw_.stickL.id;
    audio_.stickLPanel = hw_.stickL.panel;
    audio_.screen = hw_.screen.id;
    allLightsDirty_ = true;
}

uint32_t HardwareUi::inputRouting(clap_id element, uint16_t type) const
{
    if (!present() || element == CLAP_INVALID_ID)
        return 0;
    for (auto &f : hw_.face)
        if (f.is(element))
            return type == CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON
                       ? CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS
                       : 0;
    if (hw_.encoder.is(element))
        return type == CLAP_EMBEDDED_HARDWARE_EVENT_DELTA ? CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                                                          : 0;
    // the left stick plays, and the screen shows both
    if (hw_.stickL.is(element))
        return type == CLAP_EMBEDDED_HARDWARE_EVENT_AXIS
                   ? CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS | CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                   : 0;
    if (hw_.stickR.is(element))
        return type == CLAP_EMBEDDED_HARDWARE_EVENT_AXIS ? CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                                                         : 0;
    const Element *mainButtons[] = {&hw_.dpad[0],     &hw_.dpad[1],    &hw_.dpad[2],
                                    &hw_.dpad[3],     &hw_.start,      &hw_.select,
                                    &hw_.l1,          &hw_.r1,         &hw_.encoderPush,
                                    &hw_.stickLClick, &hw_.stickRClick};
    for (auto *b : mainButtons)
        if (b->is(element))
            return type == CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON
                       ? CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                       : 0;
    return 0;
}

uint32_t HardwareUi::outputRouting(clap_id element, uint16_t type) const
{
    if (!present() || element == CLAP_INVALID_ID)
        return 0;
    if (hw_.valueRing.is(element) || hw_.stickRing.is(element) || hw_.statusLed.is(element))
        return type == CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS
                   ? CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                   : 0;
    // START arrives on the main thread, so its rumble leaves from there at once
    if (hw_.rumble.is(element))
        return type == CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE
                   ? CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                   : 0;
    return 0;
}

bool HardwareUi::panelFocused(clap_id panel) const
{
    for (size_t i = 0; i < focusCount_; ++i)
        if (focus_[i].first == panel)
            return focus_[i].second;
    return focusDefault_;
}

void HardwareUi::setPanelFocus(clap_id panel, bool focused)
{
    if (panel == CLAP_INVALID_ID) {
        focusCount_ = 0;
        focusDefault_ = focused;
        return;
    }
    for (size_t i = 0; i < focusCount_; ++i)
        if (focus_[i].first == panel) {
            focus_[i].second = focused;
            return;
        }
    if (focusCount_ < focus_.size())
        focus_[focusCount_++] = {panel, focused};
}

void HardwareUi::updateDisplayLive()
{
    audio_.displayLive = present() && displayOpen_ && displayVisible_ && !suspended_ &&
                         panelFocused(hw_.screen.panel);
}

void HardwareUi::requestFrame()
{
    if (audio_.displayLive)
        hostHw_->display_request_frame(host_, hw_.screen.id);
}

void HardwareUi::requestMainThread()
{
    // whatever changed goes out at the end of the call we are in
    if (present() && !inMainThreadCall_)
        hostHw_->request_process_main_thread(host_);
}

void HardwareUi::valueChanged(int index)
{
    if (!present())
        return;
    if (index == selected_)
        valueRingDirty_ = true;
    requestMainThread();
    requestFrame();
}

void HardwareUi::selectParam(int delta)
{
    selected_ = (selected_ + delta + kNumParams) % kNumParams;
    valueRingDirty_ = true;
    requestFrame();
}

void HardwareUi::nudgeSelected(double normalisedDelta)
{
    double n = toNormalised(selected_, plugin_.values()[(size_t)selected_]) + normalisedDelta;
    plugin_.editOnce(selected_, fromNormalised(selected_, n));
}

void HardwareUi::rightStickMoved(double x, double y)
{
    stickRPos_ = {(float)x, (float)y};
    if (!flickY_ && std::abs(y) >= kFlickOn) {
        flickY_ = true;
        selectParam(y > 0 ? -1 : 1);
    } else if (flickY_ && std::abs(y) < kFlickOff) {
        flickY_ = false;
    }
    if (!flickX_ && std::abs(x) >= kFlickOn) {
        flickX_ = true;
        nudgeSelected(x > 0 ? kFlickStep : -kFlickStep);
    } else if (flickX_ && std::abs(x) < kFlickOff) {
        flickX_ = false;
    }
    requestFrame();
}

void HardwareUi::processMainThread(const clap_input_events_t *in, const clap_output_events_t *out)
{
    if (!present())
        return;
    inMainThreadCall_ = true;
    plugin_.drainToMain();
    uint32_t n = in ? in->size(in) : 0;
    for (uint32_t i = 0; i < n; ++i) {
        auto *ev = in->get(in, i);
        if (ev && ev->space_id == space_)
            handleEvent(ev, out);
    }
    sendLights(out);
    inMainThreadCall_ = false;
}

void HardwareUi::buttonPressed(clap_id id, const clap_output_events_t *out)
{
    if (hw_.dpad[0].is(id)) {
        selectParam(-1);
    } else if (hw_.dpad[1].is(id) || hw_.select.is(id)) {
        selectParam(1);
    } else if (hw_.dpad[2].is(id)) {
        nudgeSelected(-kDpadStep);
    } else if (hw_.dpad[3].is(id)) {
        nudgeSelected(kDpadStep);
    } else if (hw_.encoderPush.is(id) || hw_.stickRClick.is(id)) {
        plugin_.editOnce(selected_, kParams[(size_t)selected_].def);
    } else if (hw_.stickLClick.is(id)) {
        audio_.octave = 0;
        requestFrame();
    } else if (hw_.start.is(id)) {
        rumble(out);
    } else if (hw_.l1.is(id) || hw_.r1.is(id)) {
        audio_.octave = std::clamp(audio_.octave.load() + (hw_.l1.is(id) ? -1 : 1), -3, 3);
        requestFrame();
    }
}

void HardwareUi::rumble(const clap_output_events_t *out)
{
    // a rumble is a moment, so one nobody would feel now is dropped rather than kept for later
    if (!out || !hw_.rumble.valid() || suspended_ || !audio_.outputsStarted ||
        !panelFocused(hw_.rumble.panel))
        return;
    clap_embedded_hardware_event_rumble_t ev{};
    ev.header.size = sizeof(ev);
    ev.header.space_id = space_;
    ev.header.type = CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE;
    ev.element_id = hw_.rumble.id;
    ev.duration_ms = kRumbleMs;
    ev.intensity = kRumbleIntensity;
    out->try_push(out, &ev.header);
}

void HardwareUi::handleEvent(const clap_event_header_t *ev, const clap_output_events_t *out)
{
    switch (ev->type) {
    case CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON: {
        auto *b = eventAs<clap_embedded_hardware_event_button_t>(ev);
        if (b && b->pressed)
            buttonPressed(b->element_id, out);
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_DELTA: {
        auto *d = eventAs<clap_embedded_hardware_event_delta_t>(ev);
        if (d && hw_.encoder.is(d->element_id) && d->steps)
            nudgeSelected(d->steps * kEncoderStep);
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_AXIS: {
        auto *a = eventAs<clap_embedded_hardware_event_axis_t>(ev);
        if (!a || a->axis_count < 2)
            break;
        if (hw_.stickL.is(a->element_id)) {
            stickLPos_ = {(float)a->values[0], (float)a->values[1]};
            stickRingDirty_ = true;
            requestFrame();
        } else if (hw_.stickR.is(a->element_id)) {
            rightStickMoved(a->values[0], a->values[1]);
        }
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_RESET: {
        auto *r = eventAs<clap_embedded_hardware_event_reset_t>(ev);
        if (!r)
            break;
        // sticks centre; any held away from it are replayed next
        if (coversPanel(r->panel_id, hw_.stickL.panel)) {
            stickLPos_ = {};
            stickRingDirty_ = true;
        }
        if (coversPanel(r->panel_id, hw_.stickR.panel)) {
            stickRPos_ = {};
            flickX_ = flickY_ = false;
        }
        // delivery started, or the host gave the panel back: a FOCUS 0 follows if it did not
        audio_.outputsStarted = true;
        setPanelFocus(r->panel_id, true);
        allLightsDirty_ = true;
        updateDisplayLive();
        requestFrame();
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_FOCUS: {
        auto *f = eventAs<clap_embedded_hardware_event_focus_t>(ev);
        if (!f)
            break;
        setPanelFocus(f->panel_id, f->focused != 0);
        updateDisplayLive();
        requestFrame();
        break;
    }
    default:
        break;
    }
}

void HardwareUi::sendLights(const clap_output_events_t *out)
{
    if (!out || !audio_.outputsStarted)
        return;
    if (allLightsDirty_) {
        allLightsDirty_ = false;
        valueRingDirty_ = stickRingDirty_ = statusDirty_ = true;
    }
    auto held = plugin_.heldKeys();
    bool lit = held[0] || held[1];
    if (lit != statusLit_)
        statusDirty_ = true;
    // a light on a panel without focus keeps its flag and goes out once the focus is back
    auto ready = [this](bool dirty, const Element &e, uint32_t pixels) {
        return dirty && e.valid() && pixels && panelFocused(e.panel);
    };

    if (ready(statusDirty_, hw_.statusLed, 1)) {
        PixelsEvent p(space_, hw_.statusLed.id, UINT32_MAX, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL);
        p.colours[0] = lit ? colour(deh::rgb(255, 196, 60), 255) : clap_color_t{0, 0, 0, 0};
        if (out->try_push(out, &p.ev.header)) {
            statusLit_ = lit;
            statusDirty_ = false;
        }
    }

    if (ready(valueRingDirty_, hw_.valueRing, hw_.valueRingPixels)) {
        auto count = hw_.valueRingPixels;
        PixelsEvent p(space_, hw_.valueRing.id, std::min(count, kMaxRingPixels),
                      CLAP_EMBEDDED_HARDWARE_PIXELS_EACH);
        double n = toNormalised(selected_, plugin_.values()[(size_t)selected_]);
        if (count == 1) {
            auto a = (uint8_t)std::lround(kValueFloor + (255 - kValueFloor) * n);
            p.colours[0] = colour(paramColour(selected_), a);
        } else {
            auto on = (uint32_t)std::lround(n * count);
            auto c = colour(paramColour(selected_), 255);
            for (uint32_t i = 0; i < p.ev.count; ++i)
                p.colours[i] = i < on ? c : clap_color_t{0, 0, 0, 0};
        }
        if (out->try_push(out, &p.ev.header))
            valueRingDirty_ = false;
    }

    if (ready(stickRingDirty_, hw_.stickRing, hw_.stickRingPixels)) {
        auto count = hw_.stickRingPixels;
        PixelsEvent p(space_, hw_.stickRing.id, std::min(count, kMaxRingPixels),
                      CLAP_EMBEDDED_HARDWARE_PIXELS_EACH);
        double push = std::min(1.0, (double)std::hypot(stickLPos_[0], stickLPos_[1]));
        // clockwise from 12 o'clock, as the ring's arc is measured
        double toward = std::atan2(stickLPos_[0], stickLPos_[1]);
        if (count == 1) {
            // one light cannot point, so its hue says which way
            p.colours[0] =
                push < 0.05 ? colour(deh::rgb(255, 255, 255), kStickRingRest)
                            : rainbow(hueAt(toward),
                                      (uint8_t)std::lround(kStickRingRest + kStickRingLift * push));
        } else {
            for (uint32_t i = 0; i < p.ev.count; ++i) {
                double deg = hw_.stickRingStart + hw_.stickRingSweep * i / (count - 1);
                double at = deg * kPi / 180;
                double near = std::pow(std::max(0.0, std::cos(at - toward)), 4);
                auto a = (uint8_t)std::lround(kStickRingRest + kStickRingLift * push * near);
                p.colours[i] = rainbow(hueAt(at), a);
            }
        }
        if (out->try_push(out, &p.ev.header))
            stickRingDirty_ = false;
    }
}

DisplayState HardwareUi::displayState() const
{
    DisplayState s;
    s.values = plugin_.values();
    s.selected = selected_;
    s.octave = audio_.octave.load();
    s.held = plugin_.heldKeys();
    s.level = plugin_.level();
    plugin_.copyScope(s.scope);
    s.sticks = hw_.stickL.valid() || hw_.stickR.valid();
    s.stickL = stickLPos_;
    s.stickR = stickRPos_;
    return s;
}

bool HardwareUi::displayPreferredApi(clap_id display, const char **api) const
{
    if (!api || !present() || !hw_.screen.is(display))
        return false;
    *api = CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS;
    return true;
}

bool HardwareUi::displayOpen(clap_id display, const clap_embedded_hardware_display_config_t *config)
{
    if (!present() || !hw_.screen.is(display) || !config || !config->api ||
        std::strcmp(config->api, CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS) != 0)
        return false;
    displayOpen_ = true;
    havePainted_ = false;
    updateDisplayLive();
    return true;
}

void HardwareUi::displaySetVisible(clap_id display, bool visible)
{
    if (!hw_.screen.is(display))
        return;
    displayVisible_ = visible;
    updateDisplayLive();
}

uint32_t HardwareUi::displayRender(clap_id display, const clap_embedded_hardware_frame_t *frame)
{
    if (!displayOpen_ || !hw_.screen.is(display) || !frame || !frame->api ||
        std::strcmp(frame->api, CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS) != 0)
        return CLAP_EMBEDDED_HARDWARE_RENDER_FAILED;
    auto *px = frame->surface.pixels;
    if (!px || !px->data || px->stride_bytes < frame->width * 4)
        return CLAP_EMBEDDED_HARDWARE_RENDER_FAILED;

    plugin_.drainToMain();
    auto state = displayState();
    // the scope moves while there is sound
    if (state.level > 1e-3f || state.held[0] || state.held[1])
        requestFrame();
    bool sameCanvas =
        havePainted_ && frame->width == paintedWidth_ && frame->height == paintedHeight_;
    uint32_t changed = sameCanvas ? changedRegions(painted_, state) : kAllRegions;
    if (!changed)
        return CLAP_EMBEDDED_HARDWARE_RENDER_UNCHANGED;

    deh::Canvas c(static_cast<uint32_t *>(px->data), (int)frame->width, (int)frame->height,
                  (int)px->stride_bytes);
    // only a buffer of age 1 holds our last frame to draw the changes over
    bool partial = changed != kAllRegions && px->buffer_age == 1 && px->damage &&
                   (uint32_t)std::popcount(changed) <= px->damage_capacity;
    px->damage_count = 0;
    if (partial) {
        renderDisplay(c, state, changed);
        for (int region = 0; region < kRegionCount; ++region) {
            auto r = displayRegion(c.width(), c.height(), region, state.sticks);
            if (!(changed & (1u << region)) || r.empty())
                continue;
            px->damage[px->damage_count++] = {(uint32_t)r.x, (uint32_t)r.y, (uint32_t)r.w,
                                              (uint32_t)r.h};
        }
    } else {
        renderDisplay(c, state);
    }
    painted_ = state;
    havePainted_ = true;
    paintedWidth_ = frame->width;
    paintedHeight_ = frame->height;
    return CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED;
}

void HardwareUi::displayClose(clap_id display)
{
    if (!hw_.screen.is(display))
        return;
    displayOpen_ = false;
    displayVisible_ = false;
    havePainted_ = false;
    updateDisplayLive();
}

void HardwareUi::hardwareChanged()
{
    if (!present())
        return;
    readHardware();
    updateDisplayLive();
}

void HardwareUi::suspend()
{
    suspended_ = true;
    updateDisplayLive();
}

void HardwareUi::resume()
{
    suspended_ = false;
    allLightsDirty_ = true;
    updateDisplayLive();
}

const clap_plugin_embedded_hardware_t kEmbeddedExtension = {
    [](const clap_plugin_t *p, clap_id e, uint16_t type) { return ui(p).inputRouting(e, type); },
    [](const clap_plugin_t *p, clap_id e, uint16_t type) { return ui(p).outputRouting(e, type); },
    [](const clap_plugin_t *p, const clap_input_events_t *in, const clap_output_events_t *out) {
        ui(p).processMainThread(in, out);
    },
    [](const clap_plugin_t *p) { ui(p).hardwareChanged(); },
    [](const clap_plugin_t *p, clap_id d, const char **api) {
        return ui(p).displayPreferredApi(d, api);
    },
    [](const clap_plugin_t *p, clap_id d, const clap_embedded_hardware_display_config_t *c) {
        return ui(p).displayOpen(d, c);
    },
    [](const clap_plugin_t *p, clap_id d, bool visible) { ui(p).displaySetVisible(d, visible); },
    [](const clap_plugin_t *p, clap_id d, const clap_embedded_hardware_frame_t *f) {
        return ui(p).displayRender(d, f);
    },
    [](const clap_plugin_t *p, clap_id d) { ui(p).displayClose(d); },
    [](const clap_plugin_t *p) { ui(p).suspend(); },
    [](const clap_plugin_t *p) { ui(p).resume(); },
};

} // namespace sawfilter

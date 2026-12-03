#include "saw_filter.h"

#include <clap/ext/event-registry.h>

#include <algorithm>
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

SawFilter *self(const clap_plugin_t *p)
{
    return static_cast<SawFilter *>(p->plugin_data);
}

template <typename T> const T *eventAs(const clap_event_header_t *ev)
{
    return ev->size >= sizeof(T) ? reinterpret_cast<const T *>(ev) : nullptr;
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

// a PIXELS event with room for its colours behind it
struct PixelsEvent
{
    clap_embedded_hardware_event_pixels_t ev;
    clap_color_t colours[kMaxRingPixels];
};
static_assert(offsetof(PixelsEvent, colours) == sizeof(clap_embedded_hardware_event_pixels_t));
} // namespace

void SawFilter::initHardware()
{
    auto *eh = static_cast<const clap_host_embedded_hardware_t *>(
        host->get_extension(host, CLAP_EXT_EMBEDDED_HARDWARE));
    auto *reg = static_cast<const clap_host_event_registry_t *>(
        host->get_extension(host, CLAP_EXT_EVENT_REGISTRY));
    // asking for the space is the opt in, so only ask a host which has the extension
    uint16_t space = UINT16_MAX;
    if (!eh || !reg || !reg->query(host, CLAP_EXT_EMBEDDED_HARDWARE, &space))
        return;
    hostHw = eh;
    hwSpace = space;
    hwPresent = true;
    readHardware();
}

void SawFilter::readHardware()
{
    hw = Hardware{};
    // every element of every device, which this plugin treats as one set of controls
    std::vector<clap_embedded_hardware_element_info_t> elements;
    uint32_t devices = hostHw->count_devices(host);
    for (uint32_t d = 0; d < devices; ++d) {
        clap_embedded_hardware_device_info_t device{};
        if (!hostHw->get_device(host, d, &device))
            continue;
        uint32_t panels = hostHw->count_panels(host, device.id);
        for (uint32_t p = 0; p < panels; ++p) {
            clap_embedded_hardware_panel_info_t panel{};
            if (!hostHw->get_panel(host, device.id, p, &panel))
                continue;
            uint32_t n = hostHw->count_elements(host, panel.id);
            for (uint32_t i = 0; i < n; ++i) {
                clap_embedded_hardware_element_info_t info{};
                if (hostHw->get_element(host, panel.id, i, &info))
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
        return hostHw->get_element_detail(host, id, CLAP_EMBEDDED_HARDWARE_DETAIL_AXES, &a.header,
                                          sizeof(a))
                   ? a.axis_count
                   : 0u;
    };
    auto graphic = [this](clap_id id) {
        clap_embedded_hardware_detail_display_t d{};
        return hostHw->get_element_detail(host, id, CLAP_EMBEDDED_HARDWARE_DETAIL_DISPLAY,
                                          &d.header, sizeof(d)) &&
               d.display_kind == CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC;
    };
    auto pixelCount = [this](clap_id id) {
        clap_embedded_hardware_detail_light_t l{};
        return hostHw->get_element_detail(host, id, CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT, &l.header,
                                          sizeof(l))
                   ? l.pixel_count
                   : 0u;
    };

    bool pushable = false;
    for (auto &e : elements) {
        if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_BUTTON) {
            switch (e.role) {
            case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_UP:
                take(hw.dpad[0], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_DOWN:
                take(hw.dpad[1], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_LEFT:
                take(hw.dpad[2], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_RIGHT:
                take(hw.dpad[3], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_SOUTH:
                take(hw.face[kSouth], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_EAST:
                take(hw.face[kEast], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_WEST:
                take(hw.face[kWest], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_NORTH:
                take(hw.face[kNorth], e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_START:
                take(hw.start, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_SELECT:
                take(hw.select, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_MENU:
                take(hw.menu, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_L1:
                take(hw.l1, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_R1:
                take(hw.r1, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L_CLICK:
                take(hw.stickLClick, e);
                break;
            case CLAP_EMBEDDED_HARDWARE_INPUT_STICK_R_CLICK:
                take(hw.stickRClick, e);
                break;
            default:
                break;
            }
        } else if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_STICK && axisCount(e.id) >= 2) {
            if (e.role == CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L)
                take(hw.stickL, e);
            else if (e.role == CLAP_EMBEDDED_HARDWARE_INPUT_STICK_R)
                take(hw.stickR, e);
        } else if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_ENCODER) {
            // encoders have no role; the first with a push switch wins
            bool p = e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_PUSHABLE;
            if (!hw.encoder.valid() || (p && !pushable)) {
                hw.encoder = {e.id, e.panel_id};
                pushable = p;
            }
        } else if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_LED &&
                   e.role == CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STATUS) {
            take(hw.statusLed, e);
        } else if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY &&
                   e.role == CLAP_EMBEDDED_HARDWARE_OUTPUT_SCREEN && graphic(e.id)) {
            take(hw.screen, e);
        } else if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE &&
                   e.role == CLAP_EMBEDDED_HARDWARE_OUTPUT_RUMBLE) {
            take(hw.rumble, e);
        }
    }
    for (auto &e : elements)
        if (hw.encoder.valid() && e.parent_id == hw.encoder.id &&
            e.kind == CLAP_EMBEDDED_HARDWARE_KIND_BUTTON)
            take(hw.encoderPush, e);
    auto ringOf = [&](const Element &parent, Element &ring, uint32_t &pixels) {
        if (!parent.valid() || ring.valid())
            return;
        for (auto &e : elements)
            if (e.parent_id == parent.id && e.kind == CLAP_EMBEDDED_HARDWARE_KIND_LED_RING) {
                take(ring, e);
                pixels = std::min(pixelCount(e.id), kMaxRingPixels);
                return;
            }
    };
    ringOf(hw.encoder, hw.ring, hw.ringPixels);
    ringOf(hw.stickR, hw.ring, hw.ringPixels);
    ringOf(hw.stickL, hw.stickRing, hw.stickRingPixels);

    for (int f = 0; f < kFaces; ++f) {
        faceIds[(size_t)f] = hw.face[f].id;
        facePanels[(size_t)f] = hw.face[f].panel;
    }
    rumbleId = hw.rumble.id;
    rumblePanel = hw.rumble.panel;
    stickLId = hw.stickL.id;
    stickLPanel = hw.stickL.panel;
    screenId = hw.screen.id;
    lightsDirty = true;
}

uint32_t SawFilter::inputRouting(clap_id element, uint16_t type) const
{
    if (!hwPresent || element == CLAP_INVALID_ID)
        return 0;
    for (auto &f : hw.face)
        if (f.is(element))
            return type == CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON
                       ? CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS
                       : 0;
    if (hw.encoder.is(element))
        return type == CLAP_EMBEDDED_HARDWARE_EVENT_DELTA ? CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                                                          : 0;
    // the left stick plays, and the screen shows both
    if (hw.stickL.is(element))
        return type == CLAP_EMBEDDED_HARDWARE_EVENT_AXIS
                   ? CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS | CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                   : 0;
    if (hw.stickR.is(element))
        return type == CLAP_EMBEDDED_HARDWARE_EVENT_AXIS ? CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                                                         : 0;
    const Element *mainButtons[] = {&hw.dpad[0], &hw.dpad[1],     &hw.dpad[2],     &hw.dpad[3],
                                    &hw.start,   &hw.select,      &hw.menu,        &hw.l1,
                                    &hw.r1,      &hw.encoderPush, &hw.stickLClick, &hw.stickRClick};
    for (auto *b : mainButtons)
        if (b->is(element))
            return type == CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON
                       ? CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                       : 0;
    return 0;
}

uint32_t SawFilter::outputRouting(clap_id element, uint16_t type) const
{
    if (!hwPresent || element == CLAP_INVALID_ID)
        return 0;
    if (hw.ring.is(element) || hw.stickRing.is(element) || hw.statusLed.is(element))
        return type == CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS
                   ? CLAP_EMBEDDED_HARDWARE_ROUTE_MAIN_THREAD
                   : 0;
    if (hw.rumble.is(element))
        return type == CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE ? CLAP_EMBEDDED_HARDWARE_ROUTE_PROCESS
                                                           : 0;
    return 0;
}

bool SawFilter::panelFocused(clap_id panel) const
{
    for (size_t i = 0; i < focusCount; ++i)
        if (focus[i].first == panel)
            return focus[i].second;
    return focusDefault;
}

void SawFilter::setPanelFocus(clap_id panel, bool focused)
{
    if (panel == CLAP_INVALID_ID) {
        focusCount = 0;
        focusDefault = focused;
        return;
    }
    for (size_t i = 0; i < focusCount; ++i)
        if (focus[i].first == panel) {
            focus[i].second = focused;
            return;
        }
    if (focusCount < focus.size())
        focus[focusCount++] = {panel, focused};
}

void SawFilter::updateDisplayLive()
{
    displayLive =
        hwPresent && displayIsOpen && displayVisible && !suspended && panelFocused(hw.screen.panel);
}

void SawFilter::requestFrame()
{
    if (displayLive)
        hostHw->display_request_frame(host, hw.screen.id);
}

void SawFilter::requestMainThread()
{
    // whatever changed goes out at the end of the call we are in
    if (hwPresent && !inMainThreadCall)
        hostHw->request_process_main_thread(host);
}

void SawFilter::selectParam(int delta)
{
    selected = (selected + delta + kNumParams) % kNumParams;
    ringDirty = true;
    requestFrame();
}

void SawFilter::nudgeSelected(double normalisedDelta)
{
    double n = toNormalised(selected, mainValues[(size_t)selected]) + normalisedDelta;
    editOnce(selected, fromNormalised(selected, n));
}

void SawFilter::rightStickMoved(double x, double y)
{
    stickR = {(float)x, (float)y};
    if (!flickY && std::abs(y) >= kFlickOn) {
        flickY = true;
        selectParam(y > 0 ? -1 : 1);
    } else if (flickY && std::abs(y) < kFlickOff) {
        flickY = false;
    }
    if (!flickX && std::abs(x) >= kFlickOn) {
        flickX = true;
        nudgeSelected(x > 0 ? kFlickStep : -kFlickStep);
    } else if (flickX && std::abs(x) < kFlickOff) {
        flickX = false;
    }
    requestFrame();
}

void SawFilter::processMainThread(const clap_input_events_t *in, const clap_output_events_t *out)
{
    if (!hwPresent)
        return;
    inMainThreadCall = true;
    drainToMain();
    uint32_t n = in ? in->size(in) : 0;
    for (uint32_t i = 0; i < n; ++i) {
        auto *ev = in->get(in, i);
        if (ev && ev->space_id == hwSpace)
            handleMainHardwareEvent(ev);
    }
    sendLights(out);
    inMainThreadCall = false;
}

void SawFilter::handleMainHardwareEvent(const clap_event_header_t *ev)
{
    switch (ev->type) {
    case CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON: {
        auto *b = eventAs<clap_embedded_hardware_event_button_t>(ev);
        if (!b || !b->pressed)
            break;
        auto id = b->element_id;
        if (hw.dpad[0].is(id))
            selectParam(-1);
        else if (hw.dpad[1].is(id) || hw.select.is(id))
            selectParam(1);
        else if (hw.dpad[2].is(id))
            nudgeSelected(-kDpadStep);
        else if (hw.dpad[3].is(id))
            nudgeSelected(kDpadStep);
        else if (hw.encoderPush.is(id) || hw.stickRClick.is(id))
            editOnce(selected, kParams[(size_t)selected].def);
        else if (hw.stickLClick.is(id)) {
            octave = 0;
            requestFrame();
        } else if (hw.start.is(id))
            rumblePending = hw.rumble.valid();
        else if (hw.l1.is(id) || hw.r1.is(id)) {
            octave = std::clamp(octave.load() + (hw.l1.is(id) ? -1 : 1), -3, 3);
            requestFrame();
        }
        // menu is the host's; nothing of ours hangs on it
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_DELTA: {
        auto *d = eventAs<clap_embedded_hardware_event_delta_t>(ev);
        if (d && hw.encoder.is(d->element_id) && d->steps)
            nudgeSelected(d->steps * kEncoderStep);
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_AXIS: {
        auto *a = eventAs<clap_embedded_hardware_event_axis_t>(ev);
        if (!a || a->axis_count < 2)
            break;
        if (hw.stickL.is(a->element_id)) {
            stickL = {(float)a->values[0], (float)a->values[1]};
            stickRingDirty = true;
            requestFrame();
        } else if (hw.stickR.is(a->element_id)) {
            rightStickMoved(a->values[0], a->values[1]);
        }
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_RESET: {
        auto *r = eventAs<clap_embedded_hardware_event_reset_t>(ev);
        if (!r)
            break;
        // sticks centre; any held away from it are replayed next
        if (r->panel_id == CLAP_INVALID_ID || r->panel_id == hw.stickL.panel)
            stickL = {};
        if (r->panel_id == CLAP_INVALID_ID || r->panel_id == hw.stickR.panel) {
            stickR = {};
            flickX = flickY = false;
        }
        // nothing is held on this thread; a reset means delivery started or the focus is back
        outputsStarted = true;
        setPanelFocus(r->panel_id, true);
        lightsDirty = true;
        updateDisplayLive();
        requestFrame();
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_FOCUS: {
        auto *f = eventAs<clap_embedded_hardware_event_focus_t>(ev);
        if (!f)
            break;
        setPanelFocus(f->panel_id, f->focused != 0);
        if (f->focused)
            lightsDirty = true;
        updateDisplayLive();
        requestFrame();
        break;
    }
    default:
        break;
    }
}

void SawFilter::sendLights(const clap_output_events_t *out)
{
    if (!out || !outputsStarted)
        return;
    auto held = heldKeys();
    bool lit = held[0] || held[1];
    bool statusPending = false, ringPending = false, stickRingPending = false;

    auto header = [this](PixelsEvent &p, clap_id element, uint32_t count, uint32_t mode) {
        p.ev.header.size = CLAP_EMBEDDED_HARDWARE_PIXELS_SIZE(
            mode == CLAP_EMBEDDED_HARDWARE_PIXELS_FILL ? 1 : count);
        p.ev.header.space_id = hwSpace;
        p.ev.header.type = CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS;
        p.ev.element_id = element;
        p.ev.first = 0;
        p.ev.count = count;
        p.ev.mode = mode;
    };

    if (hw.statusLed.valid() && (lightsDirty || lit != statusLit)) {
        if (panelFocused(hw.statusLed.panel)) {
            PixelsEvent p{};
            header(p, hw.statusLed.id, UINT32_MAX, CLAP_EMBEDDED_HARDWARE_PIXELS_FILL);
            p.colours[0] = lit ? colour(deh::rgb(255, 196, 60), 255) : clap_color_t{0, 0, 0, 0};
            if (out->try_push(out, &p.ev.header))
                statusLit = lit;
            else
                statusPending = true;
        } else {
            statusPending = true;
        }
    }

    if (hw.ring.valid() && hw.ringPixels && (lightsDirty || ringDirty)) {
        if (panelFocused(hw.ring.panel)) {
            PixelsEvent p{};
            header(p, hw.ring.id, hw.ringPixels, CLAP_EMBEDDED_HARDWARE_PIXELS_EACH);
            double n = toNormalised(selected, mainValues[(size_t)selected]);
            if (hw.ringPixels == 1) {
                // the param's colour, brighter as its value rises
                auto a = (uint8_t)std::lround(kValueFloor + (255 - kValueFloor) * n);
                p.colours[0] = colour(paramColour(selected), a);
            } else {
                auto on = (uint32_t)std::lround(n * hw.ringPixels);
                auto c = colour(paramColour(selected), 255);
                for (uint32_t i = 0; i < hw.ringPixels; ++i)
                    p.colours[i] = i < on ? c : clap_color_t{0, 0, 0, 0};
            }
            if (!out->try_push(out, &p.ev.header))
                ringPending = true;
        } else {
            ringPending = true;
        }
    }
    if (hw.stickRing.valid() && hw.stickRingPixels && (lightsDirty || stickRingDirty)) {
        if (panelFocused(hw.stickRing.panel)) {
            PixelsEvent p{};
            auto n = hw.stickRingPixels;
            header(p, hw.stickRing.id, n, CLAP_EMBEDDED_HARDWARE_PIXELS_EACH);
            double push = std::min(1.0, (double)std::hypot(stickL[0], stickL[1]));
            double toward = std::atan2(stickL[0], stickL[1]);
            // one light: dim white at rest, then the hue of the way the stick points
            if (n == 1)
                p.colours[0] =
                    push < 0.05
                        ? colour(deh::rgb(255, 255, 255), kStickRingRest)
                        : rainbow(std::fmod(toward / (2 * kPi) + 1, 1.0),
                                  (uint8_t)std::lround(kStickRingRest + kStickRingLift * push));
            // a dim rainbow, brightest where the stick points
            for (uint32_t i = 0; n > 1 && i < n; ++i) {
                double at = 2 * kPi * i / n;
                double near = std::pow(std::max(0.0, std::cos(at - toward)), 4);
                auto a = (uint8_t)std::lround(kStickRingRest + kStickRingLift * push * near);
                p.colours[i] = rainbow((double)i / n, a);
            }
            if (!out->try_push(out, &p.ev.header))
                stickRingPending = true;
        } else {
            stickRingPending = true;
        }
    }
    lightsDirty = statusPending;
    ringDirty = ringPending;
    stickRingDirty = stickRingPending;
}

DisplayState SawFilter::displayState() const
{
    DisplayState s;
    s.values = mainValues;
    s.selected = selected;
    s.octave = octave.load();
    s.held = heldKeys();
    s.level = level();
    copyScope(s.scope);
    s.sticks = hw.stickL.valid() || hw.stickR.valid();
    s.stickL = stickL;
    s.stickR = stickR;
    return s;
}

bool SawFilter::displayOpen(clap_id display, const clap_embedded_hardware_display_config_t *config)
{
    if (!hwPresent || !hw.screen.is(display) || !config || !config->api ||
        std::strcmp(config->api, CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS) != 0)
        return false;
    displayIsOpen = true;
    displayWidth = config->width;
    displayHeight = config->height;
    updateDisplayLive();
    return true;
}

uint32_t SawFilter::displayRender(clap_id display, const clap_embedded_hardware_frame_t *frame)
{
    if (!displayIsOpen || !hw.screen.is(display) || !frame || !frame->api ||
        std::strcmp(frame->api, CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS) != 0)
        return CLAP_EMBEDDED_HARDWARE_RENDER_FAILED;
    auto *px = frame->surface.pixels;
    if (!px || !px->data || px->stride_bytes < frame->width * 4)
        return CLAP_EMBEDDED_HARDWARE_RENDER_FAILED;
    // the whole canvas is redrawn, so no damage is listed
    px->damage_count = 0;
    drainToMain();
    deh::Canvas c(static_cast<uint32_t *>(px->data), (int)frame->width, (int)frame->height,
                  (int)px->stride_bytes);
    auto state = displayState();
    renderDisplay(c, state);
    // keep the scope moving while there is sound
    if (state.level > 1e-3f || state.held[0] || state.held[1])
        requestFrame();
    return CLAP_EMBEDDED_HARDWARE_RENDER_RENDERED;
}

void SawFilter::suspend()
{
    suspended = true;
    updateDisplayLive();
}

void SawFilter::resume()
{
    suspended = false;
    lightsDirty = true;
    updateDisplayLive();
}

void SawFilter::handleAudioHardwareEvent(const clap_event_header_t *ev)
{
    switch (ev->type) {
    case CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON: {
        auto *b = eventAs<clap_embedded_hardware_event_button_t>(ev);
        if (!b)
            break;
        for (int f = 0; f < kFaces; ++f) {
            if (b->element_id == CLAP_INVALID_ID || faceIds[(size_t)f] != b->element_id)
                continue;
            auto &key = faceKey[(size_t)f];
            if (key >= 0)
                synth.noteOff(key, Synth::kInternalChannel);
            key = -1;
            if (b->pressed) {
                key = std::clamp(kBaseKey + 12 * octave.load() + kFaceOffsets[f], 0, 127);
                double v = b->velocity > 0 ? std::min(b->velocity, 1.0) : 1.0;
                synth.noteOn(key, v, -1, 0, Synth::kInternalChannel);
            }
        }
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_AXIS: {
        auto *a = eventAs<clap_embedded_hardware_event_axis_t>(ev);
        auto id = stickLId.load();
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
        if (r->panel_id == CLAP_INVALID_ID || r->panel_id == stickLPanel) {
            synth.setBend(0);
            synth.setCutoffOffset(0);
        }
        for (int f = 0; f < kFaces; ++f) {
            auto &key = faceKey[(size_t)f];
            if (key < 0 || (r->panel_id != CLAP_INVALID_ID && facePanels[(size_t)f] != r->panel_id))
                continue;
            synth.noteOff(key, Synth::kInternalChannel);
            key = -1;
        }
        if (r->panel_id == CLAP_INVALID_ID || r->panel_id == rumblePanel)
            audioFocus = true;
        // delivery has started: the main thread sends the first state of the lights
        if (!outputsStarted.exchange(true))
            hostHw->request_process_main_thread(host);
        break;
    }
    case CLAP_EMBEDDED_HARDWARE_EVENT_FOCUS: {
        auto *f = eventAs<clap_embedded_hardware_event_focus_t>(ev);
        if (f && (f->panel_id == CLAP_INVALID_ID || f->panel_id == rumblePanel))
            audioFocus = f->focused != 0;
        break;
    }
    default:
        break;
    }
}

void SawFilter::audioHardwareOutputs(const clap_output_events_t *out)
{
    if (!hwPresent || !rumblePending.exchange(false))
        return;
    auto id = rumbleId.load();
    if (id == CLAP_INVALID_ID || !audioFocus || !outputsStarted)
        return;
    clap_embedded_hardware_event_rumble_t ev{};
    ev.header.size = sizeof(ev);
    ev.header.space_id = hwSpace;
    ev.header.type = CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE;
    ev.element_id = id;
    ev.duration_ms = kRumbleMs;
    ev.intensity = kRumbleIntensity;
    out->try_push(out, &ev.header);
}

void SawFilter::afterAudioBlock()
{
    if (!hwPresent)
        return;
    auto held = heldKeys();
    if (held == lastHeld)
        return;
    bool was = lastHeld[0] || lastHeld[1];
    bool now = held[0] || held[1];
    lastHeld = held;
    if (was != now && outputsStarted)
        hostHw->request_process_main_thread(host);
    if (displayLive)
        hostHw->display_request_frame(host, screenId.load());
}

const clap_plugin_embedded_hardware_t kEmbeddedExtension = {
    [](const clap_plugin_t *p, clap_id element, uint16_t type) {
        return self(p)->inputRouting(element, type);
    },
    [](const clap_plugin_t *p, clap_id element, uint16_t type) {
        return self(p)->outputRouting(element, type);
    },
    [](const clap_plugin_t *p, const clap_input_events_t *in, const clap_output_events_t *out) {
        self(p)->processMainThread(in, out);
    },
    [](const clap_plugin_t *p) {
        auto *s = self(p);
        if (!s->hwPresent)
            return;
        s->readHardware();
        s->updateDisplayLive();
    },
    [](const clap_plugin_t *p, clap_id display, const char **api) {
        auto *s = self(p);
        if (!api || !s->hwPresent || !s->hw.screen.is(display))
            return false;
        *api = CLAP_EMBEDDED_HARDWARE_DISPLAY_API_PIXELS;
        return true;
    },
    [](const clap_plugin_t *p, clap_id display,
       const clap_embedded_hardware_display_config_t *config) {
        return self(p)->displayOpen(display, config);
    },
    [](const clap_plugin_t *p, clap_id display, bool visible) {
        auto *s = self(p);
        if (!s->hw.screen.is(display))
            return;
        s->displayVisible = visible;
        s->updateDisplayLive();
    },
    [](const clap_plugin_t *p, clap_id display, const clap_embedded_hardware_frame_t *frame) {
        return self(p)->displayRender(display, frame);
    },
    [](const clap_plugin_t *p, clap_id display) {
        auto *s = self(p);
        if (!s->hw.screen.is(display))
            return;
        s->displayIsOpen = false;
        s->displayVisible = false;
        s->updateDisplayLive();
    },
    [](const clap_plugin_t *p) { self(p)->suspend(); },
    [](const clap_plugin_t *p) { self(p)->resume(); },
};

} // namespace sawfilter

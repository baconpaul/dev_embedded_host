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

#include "device.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace deh::embedded
{

namespace
{
using Element = clap_embedded_hardware_element_info_t;

void copyName(char *dst, const char *src)
{
    std::snprintf(dst, CLAP_NAME_SIZE, "%s", src);
}

clap_color_t rgbColor(uint8_t r, uint8_t g, uint8_t b)
{
    return {255, r, g, b};
}

constexpr clap_color_t kNoColor{0, 0, 0, 0};

struct Place
{
    double x, y, w, h;
    uint32_t shape;
};

Element makeElement(clap_id id, clap_id panel, uint32_t kind, uint32_t role, const Place &p,
                    const char *label = "",
                    uint32_t labelPosition = CLAP_EMBEDDED_HARDWARE_LABEL_UNKNOWN)
{
    Element e{};
    e.id = id;
    e.panel_id = panel;
    e.parent_id = CLAP_INVALID_ID;
    e.kind = kind;
    e.role = role;
    e.x_mm = p.x;
    e.y_mm = p.y;
    e.width_mm = p.w;
    e.height_mm = p.h;
    e.shape = p.shape;
    copyName(e.label, label);
    e.label_position = label[0] ? labelPosition : (uint32_t)CLAP_EMBEDDED_HARDWARE_LABEL_UNKNOWN;
    e.label_color = kNoColor;
    e.cap_color = kNoColor;
    return e;
}

Element button(clap_id id, clap_id panel, uint32_t role, const Place &p, const char *label = "",
               uint32_t labelPosition = CLAP_EMBEDDED_HARDWARE_LABEL_UNKNOWN)
{
    auto e =
        makeElement(id, panel, CLAP_EMBEDDED_HARDWARE_KIND_BUTTON, role, p, label, labelPosition);
    e.flags = CLAP_EMBEDDED_HARDWARE_FLAG_MOMENTARY;
    return e;
}

constexpr uint32_t kRect = CLAP_EMBEDDED_HARDWARE_SHAPE_RECT;
constexpr uint32_t kRound = CLAP_EMBEDDED_HARDWARE_SHAPE_ROUND;
} // namespace

bool isInputKind(uint32_t kind)
{
    return kind <= CLAP_EMBEDDED_HARDWARE_KIND_MOTION;
}

bool isOutputKind(uint32_t kind)
{
    return kind >= CLAP_EMBEDDED_HARDWARE_KIND_LED && kind <= CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE;
}

bool hasPixels(uint32_t kind)
{
    return kind == CLAP_EMBEDDED_HARDWARE_KIND_LED ||
           kind == CLAP_EMBEDDED_HARDWARE_KIND_LED_RING ||
           kind == CLAP_EMBEDDED_HARDWARE_KIND_LED_STRIP;
}

std::vector<uint16_t> inputEventTypes(const Element &e)
{
    std::vector<uint16_t> r;
    switch (e.kind) {
    case CLAP_EMBEDDED_HARDWARE_KIND_BUTTON:
        r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON);
        if (e.flags & (CLAP_EMBEDDED_HARDWARE_FLAG_PRESSURE | CLAP_EMBEDDED_HARDWARE_FLAG_ANALOG))
            r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_VALUE);
        break;
    case CLAP_EMBEDDED_HARDWARE_KIND_SWITCH:
        r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_SWITCH);
        break;
    case CLAP_EMBEDDED_HARDWARE_KIND_POT:
    case CLAP_EMBEDDED_HARDWARE_KIND_FADER:
    case CLAP_EMBEDDED_HARDWARE_KIND_PEDAL:
        r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_VALUE);
        break;
    case CLAP_EMBEDDED_HARDWARE_KIND_ENCODER:
        r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_DELTA);
        break;
    case CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_STRIP:
        r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_VALUE);
        r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH);
        break;
    case CLAP_EMBEDDED_HARDWARE_KIND_STICK:
        r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_AXIS);
        break;
    case CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_SURFACE:
        r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH_POINT);
        break;
    case CLAP_EMBEDDED_HARDWARE_KIND_MOTION:
        r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_MOTION);
        break;
    default:
        return r;
    }
    if ((e.flags & CLAP_EMBEDDED_HARDWARE_FLAG_TOUCH_SENSE) &&
        e.kind != CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_STRIP)
        r.push_back(CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH);
    return r;
}

std::vector<uint16_t> outputEventTypes(const Element &e)
{
    if (hasPixels(e.kind))
        return {CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS};
    if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE)
        return {CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE};
    if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY)
        return {CLAP_EMBEDDED_HARDWARE_EVENT_TEXT};
    return {};
}

std::vector<uint32_t> detailTypes(const Element &e)
{
    switch (e.kind) {
    case CLAP_EMBEDDED_HARDWARE_KIND_BUTTON:
        if (e.flags & (CLAP_EMBEDDED_HARDWARE_FLAG_PRESSURE | CLAP_EMBEDDED_HARDWARE_FLAG_ANALOG))
            return {CLAP_EMBEDDED_HARDWARE_DETAIL_CONTINUOUS};
        return {};
    case CLAP_EMBEDDED_HARDWARE_KIND_SWITCH:
        return {CLAP_EMBEDDED_HARDWARE_DETAIL_SWITCH};
    case CLAP_EMBEDDED_HARDWARE_KIND_POT:
    case CLAP_EMBEDDED_HARDWARE_KIND_FADER:
    case CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_STRIP:
    case CLAP_EMBEDDED_HARDWARE_KIND_PEDAL:
        return {CLAP_EMBEDDED_HARDWARE_DETAIL_CONTINUOUS};
    case CLAP_EMBEDDED_HARDWARE_KIND_ENCODER:
        return {CLAP_EMBEDDED_HARDWARE_DETAIL_ENCODER};
    case CLAP_EMBEDDED_HARDWARE_KIND_STICK:
    case CLAP_EMBEDDED_HARDWARE_KIND_MOTION:
        return {CLAP_EMBEDDED_HARDWARE_DETAIL_AXES};
    case CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_SURFACE:
        return {CLAP_EMBEDDED_HARDWARE_DETAIL_TOUCH_SURFACE};
    case CLAP_EMBEDDED_HARDWARE_KIND_LED:
    case CLAP_EMBEDDED_HARDWARE_KIND_LED_RING:
    case CLAP_EMBEDDED_HARDWARE_KIND_LED_STRIP:
        return {CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT};
    case CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY:
        return {CLAP_EMBEDDED_HARDWARE_DETAIL_DISPLAY};
    case CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE:
        return {CLAP_EMBEDDED_HARDWARE_DETAIL_RUMBLE};
    default:
        return {};
    }
}

const char *detailTypeName(uint32_t type)
{
    switch (type) {
    case CLAP_EMBEDDED_HARDWARE_DETAIL_SWITCH:
        return "SWITCH";
    case CLAP_EMBEDDED_HARDWARE_DETAIL_CONTINUOUS:
        return "CONTINUOUS";
    case CLAP_EMBEDDED_HARDWARE_DETAIL_ENCODER:
        return "ENCODER";
    case CLAP_EMBEDDED_HARDWARE_DETAIL_AXES:
        return "AXES";
    case CLAP_EMBEDDED_HARDWARE_DETAIL_TOUCH_SURFACE:
        return "TOUCH_SURFACE";
    case CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT:
        return "LIGHT";
    case CLAP_EMBEDDED_HARDWARE_DETAIL_DISPLAY:
        return "DISPLAY";
    case CLAP_EMBEDDED_HARDWARE_DETAIL_RUMBLE:
        return "RUMBLE";
    default:
        return "?";
    }
}

const clap_embedded_hardware_detail_header_t *Details::get(uint32_t type) const
{
    const clap_embedded_hardware_detail_header_t *h = nullptr;
    switch (type) {
    case CLAP_EMBEDDED_HARDWARE_DETAIL_SWITCH:
        h = &sw.header;
        break;
    case CLAP_EMBEDDED_HARDWARE_DETAIL_CONTINUOUS:
        h = &continuous.header;
        break;
    case CLAP_EMBEDDED_HARDWARE_DETAIL_ENCODER:
        h = &encoder.header;
        break;
    case CLAP_EMBEDDED_HARDWARE_DETAIL_AXES:
        h = &axes.header;
        break;
    case CLAP_EMBEDDED_HARDWARE_DETAIL_TOUCH_SURFACE:
        h = &touchSurface.header;
        break;
    case CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT:
        h = &light.header;
        break;
    case CLAP_EMBEDDED_HARDWARE_DETAIL_DISPLAY:
        h = &display.header;
        break;
    case CLAP_EMBEDDED_HARDWARE_DETAIL_RUMBLE:
        h = &rumble.header;
        break;
    default:
        return nullptr;
    }
    return h->size ? h : nullptr;
}

const char *kindName(uint32_t kind)
{
    switch (kind) {
    case CLAP_EMBEDDED_HARDWARE_KIND_BUTTON:
        return "button";
    case CLAP_EMBEDDED_HARDWARE_KIND_SWITCH:
        return "switch";
    case CLAP_EMBEDDED_HARDWARE_KIND_POT:
        return "pot";
    case CLAP_EMBEDDED_HARDWARE_KIND_FADER:
        return "fader";
    case CLAP_EMBEDDED_HARDWARE_KIND_ENCODER:
        return "encoder";
    case CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_STRIP:
        return "touch strip";
    case CLAP_EMBEDDED_HARDWARE_KIND_PEDAL:
        return "pedal";
    case CLAP_EMBEDDED_HARDWARE_KIND_STICK:
        return "stick";
    case CLAP_EMBEDDED_HARDWARE_KIND_TOUCH_SURFACE:
        return "touch surface";
    case CLAP_EMBEDDED_HARDWARE_KIND_MOTION:
        return "motion";
    case CLAP_EMBEDDED_HARDWARE_KIND_LED:
        return "led";
    case CLAP_EMBEDDED_HARDWARE_KIND_LED_RING:
        return "led ring";
    case CLAP_EMBEDDED_HARDWARE_KIND_LED_STRIP:
        return "led strip";
    case CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY:
        return "display";
    case CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE:
        return "rumble";
    default:
        return "?";
    }
}

const char *eventTypeName(uint16_t type)
{
    switch (type) {
    case CLAP_EMBEDDED_HARDWARE_EVENT_BUTTON:
        return "BUTTON";
    case CLAP_EMBEDDED_HARDWARE_EVENT_SWITCH:
        return "SWITCH";
    case CLAP_EMBEDDED_HARDWARE_EVENT_VALUE:
        return "VALUE";
    case CLAP_EMBEDDED_HARDWARE_EVENT_DELTA:
        return "DELTA";
    case CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH:
        return "TOUCH";
    case CLAP_EMBEDDED_HARDWARE_EVENT_AXIS:
        return "AXIS";
    case CLAP_EMBEDDED_HARDWARE_EVENT_MOTION:
        return "MOTION";
    case CLAP_EMBEDDED_HARDWARE_EVENT_TOUCH_POINT:
        return "TOUCH_POINT";
    case CLAP_EMBEDDED_HARDWARE_EVENT_RESET:
        return "RESET";
    case CLAP_EMBEDDED_HARDWARE_EVENT_FOCUS:
        return "FOCUS";
    case CLAP_EMBEDDED_HARDWARE_EVENT_PIXELS:
        return "PIXELS";
    case CLAP_EMBEDDED_HARDWARE_EVENT_RUMBLE:
        return "RUMBLE";
    case CLAP_EMBEDDED_HARDWARE_EVENT_TEXT:
        return "TEXT";
    default:
        return "?";
    }
}

const char *roleName(uint32_t role)
{
    switch (role) {
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_UP:
        return "DPAD_UP";
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_DOWN:
        return "DPAD_DOWN";
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_LEFT:
        return "DPAD_LEFT";
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_RIGHT:
        return "DPAD_RIGHT";
    case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_SOUTH:
        return "FACE_SOUTH";
    case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_EAST:
        return "FACE_EAST";
    case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_WEST:
        return "FACE_WEST";
    case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_NORTH:
        return "FACE_NORTH";
    case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_EXTRA_1:
        return "FACE_EXTRA_1";
    case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_EXTRA_2:
        return "FACE_EXTRA_2";
    case CLAP_EMBEDDED_HARDWARE_INPUT_L1:
        return "L1";
    case CLAP_EMBEDDED_HARDWARE_INPUT_R1:
        return "R1";
    case CLAP_EMBEDDED_HARDWARE_INPUT_L2:
        return "L2";
    case CLAP_EMBEDDED_HARDWARE_INPUT_R2:
        return "R2";
    case CLAP_EMBEDDED_HARDWARE_INPUT_BACK_L1:
        return "BACK_L1";
    case CLAP_EMBEDDED_HARDWARE_INPUT_BACK_R1:
        return "BACK_R1";
    case CLAP_EMBEDDED_HARDWARE_INPUT_BACK_L2:
        return "BACK_L2";
    case CLAP_EMBEDDED_HARDWARE_INPUT_BACK_R2:
        return "BACK_R2";
    case CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L:
        return "STICK_L";
    case CLAP_EMBEDDED_HARDWARE_INPUT_STICK_R:
        return "STICK_R";
    case CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L_CLICK:
        return "STICK_L_CLICK";
    case CLAP_EMBEDDED_HARDWARE_INPUT_STICK_R_CLICK:
        return "STICK_R_CLICK";
    case CLAP_EMBEDDED_HARDWARE_INPUT_START:
        return "START";
    case CLAP_EMBEDDED_HARDWARE_INPUT_SELECT:
        return "SELECT";
    case CLAP_EMBEDDED_HARDWARE_INPUT_MENU:
        return "MENU";
    case CLAP_EMBEDDED_HARDWARE_INPUT_FUNCTION:
        return "FUNCTION";
    case CLAP_EMBEDDED_HARDWARE_INPUT_POWER:
        return "POWER";
    case CLAP_EMBEDDED_HARDWARE_INPUT_RESET:
        return "RESET";
    case CLAP_EMBEDDED_HARDWARE_INPUT_VOLUME_UP:
        return "VOLUME_UP";
    case CLAP_EMBEDDED_HARDWARE_INPUT_VOLUME_DOWN:
        return "VOLUME_DOWN";
    case CLAP_EMBEDDED_HARDWARE_INPUT_LID:
        return "LID";
    case CLAP_EMBEDDED_HARDWARE_INPUT_HEADPHONES:
        return "HEADPHONES";
    case CLAP_EMBEDDED_HARDWARE_INPUT_FUNCTION_SWITCH:
        return "FUNCTION_SWITCH";
    case CLAP_EMBEDDED_HARDWARE_INPUT_TOUCHSCREEN:
        return "TOUCHSCREEN";
    case CLAP_EMBEDDED_HARDWARE_INPUT_ACCELEROMETER:
        return "ACCELEROMETER";
    case CLAP_EMBEDDED_HARDWARE_INPUT_GYROSCOPE:
        return "GYROSCOPE";
    case CLAP_EMBEDDED_HARDWARE_OUTPUT_RUMBLE:
        return "RUMBLE";
    case CLAP_EMBEDDED_HARDWARE_OUTPUT_RUMBLE_HIGH:
        return "RUMBLE_HIGH";
    case CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STATUS:
        return "LED_STATUS";
    case CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STICK_L:
        return "LED_STICK_L";
    case CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STICK_R:
        return "LED_STICK_R";
    case CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_LIGHTBAR:
        return "LED_LIGHTBAR";
    case CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_LOGO:
        return "LED_LOGO";
    case CLAP_EMBEDDED_HARDWARE_OUTPUT_SCREEN:
        return "SCREEN";
    default:
        return "";
    }
}

int Device::elementIndex(clap_id id) const
{
    for (size_t i = 0; i < elements.size(); ++i)
        if (elements[i].id == id)
            return (int)i;
    return -1;
}

int Device::panelIndex(clap_id id) const
{
    for (size_t i = 0; i < panels.size(); ++i)
        if (panels[i].id == id)
            return (int)i;
    return -1;
}

const Element *Device::element(clap_id id) const
{
    int i = elementIndex(id);
    return i < 0 ? nullptr : &elements[(size_t)i];
}

const clap_embedded_hardware_panel_info_t *Device::panel(clap_id id) const
{
    int i = panelIndex(id);
    return i < 0 ? nullptr : &panels[(size_t)i];
}

const Element *Device::byRole(uint32_t role) const
{
    for (auto &e : elements)
        if (e.role == role)
            return &e;
    return nullptr;
}

std::vector<size_t> Device::panelElements(clap_id panel) const
{
    std::vector<size_t> r;
    for (size_t i = 0; i < elements.size(); ++i)
        if (elements[i].panel_id == panel)
            r.push_back(i);
    return r;
}

uint32_t Device::pixelCount(size_t index) const
{
    auto *l = light(index);
    return l ? l->pixel_count : 0;
}

uint32_t Device::axisCount(size_t index) const
{
    if (index >= details.size() || !details[index].axes.header.size)
        return 0;
    return details[index].axes.axis_count;
}

uint32_t Device::encoderSteps(size_t index) const
{
    if (index >= details.size() || !details[index].encoder.header.size)
        return 0;
    return details[index].encoder.steps_per_revolution;
}

const clap_embedded_hardware_detail_light_t *Device::light(size_t index) const
{
    if (index >= details.size() || !details[index].light.header.size)
        return nullptr;
    return &details[index].light;
}

const clap_embedded_hardware_detail_display_t *Device::display(size_t index) const
{
    if (index >= details.size() || !details[index].display.header.size)
        return nullptr;
    return &details[index].display;
}

double fullRingSweep(uint32_t pixels)
{
    return pixels ? 360.0 * (pixels - 1) / pixels : 0.0;
}

bool isHexColor(const std::string &s)
{
    if (s.size() != 7 || s[0] != '#')
        return false;
    for (size_t i = 1; i < 7; ++i)
        if (!std::isxdigit((unsigned char)s[i]))
            return false;
    return true;
}

namespace
{
// where each part goes, in millimetres on the main panel; centres
struct HandheldGeometry
{
    double width, height;
    double screenX, screenY, screenW, screenH;
    double dpadX, dpadY;
    double faceX, faceY;
    double stickLX, stickRX, stickY;
    double selectX, startX, systemY;
    double menuX, menuY;
    double ledX, ledY;
    double shoulderInset;
    bool stickRings;
};

// D8: screen centred between a d-pad column and a face button column, sticks below them
HandheldGeometry landscapeGeometry(double sw, double sh)
{
    HandheldGeometry g{};
    g.width = sw + 72;
    g.height = std::max(73.0, sh + 13);
    // the right column keeps its distance from the right edge, everything stays centred on y
    double dx = g.width - 152, dy = (g.height - 73) / 2;
    g.screenX = g.width / 2;
    g.screenY = 36 + dy;
    g.screenW = sw;
    g.screenH = sh;
    g.dpadX = 17;
    g.dpadY = 21 + dy;
    g.faceX = 134 + dx;
    g.faceY = 22 + dy;
    g.stickLX = 20;
    g.stickRX = 130 + dx;
    g.stickY = 46 + dy;
    g.selectX = 125.5 + dx;
    g.startX = 135.5 + dx;
    g.systemY = 65 + dy;
    g.menuX = 25;
    g.menuY = 65 + dy;
    g.ledX = 12;
    g.ledY = 65 + dy;
    g.shoulderInset = 19;
    g.stickRings = true;
    return g;
}

// a portrait handheld: screen on top, d-pad and face buttons under it, sticks at the bottom
HandheldGeometry verticalGeometry(double sw, double sh)
{
    HandheldGeometry g{};
    g.width = std::max(90.0, sw + 12);
    g.screenX = g.width / 2;
    g.screenY = 8 + sh / 2;
    g.screenW = sw;
    g.screenH = sh;
    double top = 8 + sh + 8;
    g.height = top + 52;
    g.dpadX = 18;
    g.dpadY = top + 12;
    g.faceX = g.width - 18;
    g.faceY = top + 12;
    g.menuX = g.width / 2;
    g.menuY = top + 5;
    g.selectX = g.width / 2 - 7;
    g.startX = g.width / 2 + 7;
    g.systemY = top + 20;
    g.stickLX = 21;
    g.stickRX = g.width - 21;
    g.stickY = top + 38;
    g.ledX = g.width / 2;
    g.ledY = top + 38;
    g.shoulderInset = 15;
    g.stickRings = false;
    return g;
}
} // namespace

Device makeHandheld(uint32_t screenWidth, uint32_t screenHeight, HandheldForm form)
{
    using namespace ids;
    bool vertical = form == HandheldForm::Vertical;
    double mmPerPixel = std::min(kScreenBoxWidthMm / std::max(1u, screenWidth),
                                 kScreenBoxHeightMm / std::max(1u, screenHeight));
    double sw = screenWidth * mmPerPixel, sh = screenHeight * mmPerPixel;
    auto g = vertical ? verticalGeometry(sw, sh) : landscapeGeometry(sw, sh);

    Device d;
    d.info.id = kDevice;
    d.info.flags = CLAP_EMBEDDED_HARDWARE_DEVICE_HOST;
    copyName(d.info.vendor, "Dev Embedded Host");
    copyName(d.info.product, vertical ? "Emu Handheld Vertical" : "Emu Handheld");
    copyName(d.info.model_id, vertical ? "org.example.dev-embedded-host.handheld-vertical"
                                       : "org.example.dev-embedded-host.handheld");
    copyName(d.info.chip, "");
    copyName(d.info.serial, "");
    copyName(d.info.hardware_revision, "2");
    copyName(d.info.firmware_version, "0.2.0");
    d.housingColor = vertical ? kDefaultVerticalHousingColor : kDefaultHousingColor;
    d.translucentHousing = vertical;

    clap_embedded_hardware_panel_info_t main{};
    main.id = kPanelMain;
    main.device_id = kDevice;
    main.face = CLAP_EMBEDDED_HARDWARE_FACE_FRONT;
    copyName(main.name, "Main");
    main.width_mm = g.width;
    main.height_mm = g.height;
    d.panels.push_back(main);

    // the top edge seen from above, front towards the viewer, of a case 20 mm deep
    clap_embedded_hardware_panel_info_t shoulders{};
    shoulders.id = kPanelShoulders;
    shoulders.device_id = kDevice;
    shoulders.face = CLAP_EMBEDDED_HARDWARE_FACE_TOP;
    copyName(shoulders.name, "Shoulders");
    shoulders.width_mm = g.width;
    shoulders.height_mm = 20;
    d.panels.push_back(shoulders);

    auto &els = d.elements;
    const clap_color_t capBlack = rgbColor(24, 25, 28), capWhite = rgbColor(236, 237, 240);
    const clap_color_t dpadCap = rgbColor(48, 50, 55);
    auto dpad = [&](clap_id id, uint32_t role, double x, double y, double w, double h) {
        auto e = button(id, kPanelMain, role, {x, y, w, h, kRect});
        e.cap_color = dpadCap;
        els.push_back(e);
    };
    dpad(kDpadUp, CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_UP, g.dpadX, g.dpadY - 7, 6.5, 7.5);
    dpad(kDpadDown, CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_DOWN, g.dpadX, g.dpadY + 7, 6.5, 7.5);
    dpad(kDpadLeft, CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_LEFT, g.dpadX - 7, g.dpadY, 7.5, 6.5);
    dpad(kDpadRight, CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_RIGHT, g.dpadX + 7, g.dpadY, 7.5, 6.5);

    // nintendo positions: B south, A east, Y west, X north
    auto face = [&](clap_id id, uint32_t role, double x, double y, const char *label,
                    clap_color_t colour) {
        auto e = button(id, kPanelMain, role, {x, y, 7.5, 7.5, kRound}, label,
                        CLAP_EMBEDDED_HARDWARE_LABEL_ON);
        e.cap_color = capBlack;
        e.label_color = vertical ? colour : capWhite;
        els.push_back(e);
    };
    face(kFaceSouth, CLAP_EMBEDDED_HARDWARE_INPUT_FACE_SOUTH, g.faceX, g.faceY + 7.5, "B",
         rgbColor(236, 210, 72));
    face(kFaceEast, CLAP_EMBEDDED_HARDWARE_INPUT_FACE_EAST, g.faceX + 7.5, g.faceY, "A",
         rgbColor(244, 96, 92));
    face(kFaceWest, CLAP_EMBEDDED_HARDWARE_INPUT_FACE_WEST, g.faceX - 7.5, g.faceY, "Y",
         rgbColor(112, 208, 104));
    face(kFaceNorth, CLAP_EMBEDDED_HARDWARE_INPUT_FACE_NORTH, g.faceX, g.faceY - 7.5, "X",
         rgbColor(92, 152, 255));

    // a thumb stick under the d-pad and under the face buttons, each with a click and maybe a lit
    // ring
    auto stick = [&](clap_id id, clap_id click, clap_id ring, uint32_t role, uint32_t clickRole,
                     uint32_t ringRole, double x) {
        auto s = makeElement(id, kPanelMain, CLAP_EMBEDDED_HARDWARE_KIND_STICK, role,
                             {x, g.stickY, 14, 14, kRound});
        s.flags = CLAP_EMBEDDED_HARDWARE_FLAG_PUSHABLE;
        s.cap_color = rgbColor(30, 31, 35);
        els.push_back(s);
        auto c = button(click, kPanelMain, clickRole, {x, g.stickY, 14, 14, kRound});
        c.parent_id = id;
        els.push_back(c);
        if (!g.stickRings)
            return;
        auto r = makeElement(ring, kPanelMain, CLAP_EMBEDDED_HARDWARE_KIND_LED_RING, ringRole,
                             {x, g.stickY, 20, 20, kRound});
        r.parent_id = id;
        els.push_back(r);
    };
    stick(kStickL, kStickLClick, kStickLRing, CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L,
          CLAP_EMBEDDED_HARDWARE_INPUT_STICK_L_CLICK, CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STICK_L,
          g.stickLX);
    stick(kStickR, kStickRClick, kStickRRing, CLAP_EMBEDDED_HARDWARE_INPUT_STICK_R,
          CLAP_EMBEDDED_HARDWARE_INPUT_STICK_R_CLICK, CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STICK_R,
          g.stickRX);

    auto system = [&](clap_id id, uint32_t role, double x, const char *label) {
        auto e = button(id, kPanelMain, role, {x, g.systemY, 8.5, 5, kRect}, label,
                        CLAP_EMBEDDED_HARDWARE_LABEL_ON);
        e.cap_color = capBlack;
        e.label_color = rgbColor(150, 152, 160);
        els.push_back(e);
    };
    system(kSelect, CLAP_EMBEDDED_HARDWARE_INPUT_SELECT, g.selectX, "SE");
    system(kStart, CLAP_EMBEDDED_HARDWARE_INPUT_START, g.startX, "ST");
    {
        auto e = button(kMenu, kPanelMain, CLAP_EMBEDDED_HARDWARE_INPUT_MENU,
                        {g.menuX, g.menuY, 6.5, 6.5, kRound}, "M", CLAP_EMBEDDED_HARDWARE_LABEL_ON);
        e.flags |= CLAP_EMBEDDED_HARDWARE_FLAG_HOST_SHARED;
        e.cap_color = capBlack;
        e.label_color = rgbColor(150, 152, 160);
        els.push_back(e);
    }

    // bumpers at the front edge, triggers behind them
    auto shoulder = [&](clap_id id, uint32_t role, double x, double y, const char *label,
                        clap_color_t cap) {
        auto e = button(id, kPanelShoulders, role, {x, y, 24, 7, kRect}, label,
                        CLAP_EMBEDDED_HARDWARE_LABEL_ON);
        e.cap_color = cap;
        e.label_color = rgbColor(150, 152, 160);
        els.push_back(e);
    };
    const clap_color_t bumper = rgbColor(40, 41, 46), trigger = rgbColor(30, 31, 35);
    double sl = g.shoulderInset, sr = g.width - g.shoulderInset;
    shoulder(kL1, CLAP_EMBEDDED_HARDWARE_INPUT_L1, sl, 14.5, "L1", bumper);
    shoulder(kR1, CLAP_EMBEDDED_HARDWARE_INPUT_R1, sr, 14.5, "R1", bumper);
    shoulder(kL2, CLAP_EMBEDDED_HARDWARE_INPUT_L2, sl, 5.5, "L2", trigger);
    shoulder(kR2, CLAP_EMBEDDED_HARDWARE_INPUT_R2, sr, 5.5, "R2", trigger);

    els.push_back(makeElement(kStatusLed, kPanelMain, CLAP_EMBEDDED_HARDWARE_KIND_LED,
                              CLAP_EMBEDDED_HARDWARE_OUTPUT_LED_STATUS,
                              {g.ledX, g.ledY, 2, 2, kRound}));
    els.push_back(makeElement(kScreen, kPanelMain, CLAP_EMBEDDED_HARDWARE_KIND_DISPLAY,
                              CLAP_EMBEDDED_HARDWARE_OUTPUT_SCREEN,
                              {g.screenX, g.screenY, g.screenW, g.screenH, kRect}));
    {
        // inside the case, so nowhere to place it
        auto rumble = makeElement(kRumble, kPanelMain, CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE,
                                  CLAP_EMBEDDED_HARDWARE_OUTPUT_RUMBLE, {0, 0, 0, 0, kRect});
        rumble.flags = CLAP_EMBEDDED_HARDWARE_FLAG_NO_GEOMETRY;
        els.push_back(rumble);
    }

    d.details.assign(els.size(), Details{});
    auto of = [&](clap_id id) -> Details & { return d.details[(size_t)d.elementIndex(id)]; };
    for (auto id : {kStickL, kStickR})
        present(of(id).axes, CLAP_EMBEDDED_HARDWARE_DETAIL_AXES).axis_count = 2;
    auto light = [&](clap_id id, uint32_t pixels) -> clap_embedded_hardware_detail_light_t & {
        auto &l = present(of(id).light, CLAP_EMBEDDED_HARDWARE_DETAIL_LIGHT);
        l.color_model = CLAP_EMBEDDED_HARDWARE_COLOR_RGB;
        l.brightness_steps = 256;
        l.pixel_count = pixels;
        return l;
    };
    // one rgb light behind each ring, so the whole ring is one colour
    for (auto id : {kStickLRing, kStickRRing}) {
        if (d.elementIndex(id) < 0)
            continue;
        auto &ring = light(id, 1);
        ring.arc_start_deg = 0;
        ring.arc_sweep_deg = fullRingSweep(ring.pixel_count);
    }
    light(kStatusLed, 1);
    auto &screen = present(of(kScreen).display, CLAP_EMBEDDED_HARDWARE_DETAIL_DISPLAY);
    screen.display_kind = CLAP_EMBEDDED_HARDWARE_DISPLAY_GRAPHIC;
    screen.width = screenWidth;
    screen.height = screenHeight;
    screen.color_format = CLAP_EMBEDDED_HARDWARE_DISPLAY_COLOR_FORMAT_XRGB8888;
    present(of(kRumble).rumble, CLAP_EMBEDDED_HARDWARE_DETAIL_RUMBLE).intensity_steps = 256;
    return d;
}

InputStates::InputStates(const Device &device) : states_(device.elements.size())
{
    clear();
}

void InputStates::clear()
{
    for (auto &s : states_)
        s = {};
}

} // namespace deh::embedded

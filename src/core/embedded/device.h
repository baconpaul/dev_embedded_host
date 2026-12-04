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

#ifndef DEH_CORE_EMBEDDED_DEVICE_H
#define DEH_CORE_EMBEDDED_DEVICE_H

#include <clap/clap.h>
#include <clap/ext/draft/embedded-hardware.h>

#include <cstdint>
#include <string>
#include <vector>

namespace deh::embedded
{

// the emulated handheld's ids, one space for everything, fixed so a plugin may persist them
namespace ids
{
constexpr clap_id kPanelMain = 1;
constexpr clap_id kPanelShoulders = 2;
constexpr clap_id kDevice = 3;

constexpr clap_id kDpadUp = 10;
constexpr clap_id kDpadDown = 11;
constexpr clap_id kDpadLeft = 12;
constexpr clap_id kDpadRight = 13;
constexpr clap_id kFaceSouth = 20; // B
constexpr clap_id kFaceEast = 21;  // A
constexpr clap_id kFaceWest = 22;  // Y
constexpr clap_id kFaceNorth = 23; // X
constexpr clap_id kStart = 30;
constexpr clap_id kSelect = 31;
constexpr clap_id kMenu = 32;
constexpr clap_id kL1 = 40;
constexpr clap_id kR1 = 41;
constexpr clap_id kL2 = 42;
constexpr clap_id kR2 = 43;
constexpr clap_id kStatusLed = 60;
constexpr clap_id kScreen = 70;
constexpr clap_id kRumble = 80;
constexpr clap_id kStickL = 90;
constexpr clap_id kStickLClick = 91; // L3
constexpr clap_id kStickR = 92;
constexpr clap_id kStickRClick = 93; // R3
constexpr clap_id kStickLRing = 94;
constexpr clap_id kStickRRing = 95;
} // namespace ids

bool isInputKind(uint32_t kind);
bool isOutputKind(uint32_t kind);
bool hasPixels(uint32_t kind);

// the event types the header says an element sends (inputs) or takes (outputs)
std::vector<uint16_t> inputEventTypes(const clap_embedded_hardware_element_info_t &e);
std::vector<uint16_t> outputEventTypes(const clap_embedded_hardware_element_info_t &e);
// the detail types the header says a kind has
std::vector<uint32_t> detailTypes(const clap_embedded_hardware_element_info_t &e);

const char *kindName(uint32_t kind);
const char *eventTypeName(uint16_t type);
const char *detailTypeName(uint32_t type);
// "FACE_SOUTH", "SCREEN", ...; "" for NO_ROLE or one this host does not know
const char *roleName(uint32_t role);

// what only some kinds have; a detail is present when its header.size is set
struct Details
{
    clap_embedded_hardware_detail_switch_t sw{};
    clap_embedded_hardware_detail_continuous_t continuous{};
    clap_embedded_hardware_detail_encoder_t encoder{};
    clap_embedded_hardware_detail_axes_t axes{};
    clap_embedded_hardware_detail_touch_surface_t touchSurface{};
    clap_embedded_hardware_detail_light_t light{};
    clap_embedded_hardware_detail_display_t display{};
    clap_embedded_hardware_detail_rumble_t rumble{};

    // null when absent
    const clap_embedded_hardware_detail_header_t *get(uint32_t type) const;
};

// sets header.size and type, so the detail counts as present
template <typename T> T &present(T &detail, uint32_t type)
{
    detail.header.size = sizeof(T);
    detail.header.type = type;
    return detail;
}

// one device as the extension describes it; plain data, main thread
struct Device
{
    clap_embedded_hardware_device_info_t info{};
    std::vector<clap_embedded_hardware_panel_info_t> panels;
    std::vector<clap_embedded_hardware_element_info_t> elements;
    // by element index
    std::vector<Details> details;
    // "#rrggbb"
    std::string housingColor;
    // drawn see-through, the inside showing faintly
    bool translucentHousing{false};

    // -1 when unknown
    int elementIndex(clap_id id) const;
    int panelIndex(clap_id id) const;
    const clap_embedded_hardware_element_info_t *element(clap_id id) const;
    const clap_embedded_hardware_panel_info_t *panel(clap_id id) const;
    // the first element with this role, or null
    const clap_embedded_hardware_element_info_t *byRole(uint32_t role) const;
    // the element indices on one panel, in list order
    std::vector<size_t> panelElements(clap_id panel) const;

    // shortcuts into the details, 0 or null when the element has none
    uint32_t pixelCount(size_t index) const;
    uint32_t axisCount(size_t index) const;
    uint32_t encoderSteps(size_t index) const;
    const clap_embedded_hardware_detail_light_t *light(size_t index) const;
    const clap_embedded_hardware_detail_display_t *display(size_t index) const;
};

enum class HandheldForm
{
    Landscape,
    Vertical
};

// the screen fills this much of the case whatever its pixels, keeping its aspect
constexpr double kScreenBoxWidthMm = 80;
constexpr double kScreenBoxHeightMm = 60;
constexpr uint32_t kMinScreenSide = 128;
constexpr uint32_t kMaxScreenSide = 4096;

// D8: "Dev Embedded Host / Emu Handheld", or its portrait sibling without stick lights
Device makeHandheld(uint32_t screenWidth = 640, uint32_t screenHeight = 480,
                    HandheldForm form = HandheldForm::Landscape);
constexpr const char *kDefaultHousingColor = "#1e1f23";
constexpr const char *kDefaultVerticalHousingColor = "#2aa59b";

// "#rrggbb", case insensitive
bool isHexColor(const std::string &s);
// the arc_sweep_deg of a ring of evenly spaced pixels all the way round
double fullRingSweep(uint32_t pixels);

// where one input is now: what a RESET replays and get_input_state answers
struct InputState
{
    uint32_t pressed{0};
    uint32_t touched{0};
    // SWITCH: the selected position
    uint32_t position{0};
    // POT, FADER, PEDAL, TOUCH_STRIP; BUTTON with PRESSURE or ANALOG
    double value{0};
    // STICK, MOTION
    double axes[3]{};
};

// what every input is doing now, by element index
class InputStates
{
  public:
    explicit InputStates(const Device &device);

    InputState &at(size_t index) { return states_[index]; }
    const InputState &at(size_t index) const { return states_[index]; }
    size_t size() const { return states_.size(); }
    // everything released and centred
    void clear();

  private:
    std::vector<InputState> states_;
};

} // namespace deh::embedded

#endif // DEH_CORE_EMBEDDED_DEVICE_H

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

#ifndef DEH_APP_REMOTE_CONTROLS_VIEW_H
#define DEH_APP_REMOTE_CONTROLS_VIEW_H

#include "canvas_view.h"

#include "canvas/canvas.h"
#include "core/plugin_instance.h"

#include <array>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace deh
{

constexpr int kRemoteSlots = CLAP_REMOTE_CONTROLS_COUNT;

enum class RemoteControlKind
{
    Knob,
    Switch
};

struct RemoteSlotModel
{
    bool present{false};
    // shown, dimmed, but not editable
    bool readOnly{false};
    std::string name;
    std::string value;
    double normalised{0};
    RemoteControlKind kind{RemoteControlKind::Knob};
    // detents on a stepped knob, 0 when continuous or too many to draw
    int detents{0};
};

// everything the remote controls view draws, so it renders without a plugin
struct RemoteViewModel
{
    std::string pluginName;
    std::string section;
    std::string pageName;
    int page{0};
    int pageCount{0};
    // one label per page, or empty when there are too many to show as tabs
    std::vector<std::string> pageTabs;
    std::array<RemoteSlotModel, kRemoteSlots> slots;
    int selected{-1};
    int active{-1};
    // a line under the page bar, or the whole body when there are no slots
    std::string notice;
    bool hasSlots{true};
};

namespace remote_layout
{
constexpr int kWidth = 640;
constexpr int kHeight = 400;
constexpr int kMaxTabs = 8;
Rect prevButton();
Rect nextButton();
Rect pageLabel();
// empty when count is more than kMaxTabs
Rect tab(int index, int count);
Rect slot(int index);
} // namespace remote_layout

// "section / page (n of m)"
std::string remotePageLabel(const RemoteViewModel &m);
// c is the logical size times scale
void renderRemoteControls(Canvas &c, const RemoteViewModel &m, double scale = 1.0);
// one slot over a frame renderRemoteControls drew, so a knob turn repaints only its slot
void renderRemoteSlot(Canvas &c, const RemoteViewModel &m, int index, double scale = 1.0);
// which slots differ between two frames, or all of them when anything else does
std::array<bool, kRemoteSlots> remoteSlotsToPaint(const RemoteViewModel &before,
                                                  const RemoteViewModel &after, bool &whole);

struct ParamRange
{
    double min{0};
    double max{1};
    bool stepped{false};
};

// two stepped positions make a switch
RemoteControlKind remoteKind(const ParamRange &r);
// positions to mark on a knob, 0 when continuous or too many to draw
int remoteDetents(const ParamRange &r);

double remoteNormalised(const ParamRange &r, double value);
// the value after a drag of dyPixels upwards from where it started at start
double remoteDragValue(const ParamRange &r, double start, double dyPixels, bool fine);
// the value after notches of wheel or arrow key; stepped ranges move whole steps
double remoteStepValue(const ParamRange &r, double value, double notches, bool fine);

// the plugin's remote control pages in a host-drawn window
class RemoteControlsView : public CanvasView, public PluginInstance::Observer
{
  public:
    RemoteControlsView(Platform &platform, PluginInstance &instance,
                       std::function<void()> onClosed);
    ~RemoteControlsView() override;

    bool open(std::string &err);
    // ends any drag, then closes the window; safe to call twice
    void close();
    void hide() override;

    RemoteViewModel model() const;
    void setPage(int index);
    int pageCount() const { return (int)pages_.size(); }
    // pages the plugin offers, not counting the params fallback
    int remotePageCount() const { return fallback_ ? 0 : (int)pages_.size(); }

    void paint(Canvas &canvas, double scale) override;
    void onMouseDown(int x, int y, MouseButton button, uint32_t mods, int clicks) override;
    void onMouseUp(int x, int y, MouseButton button, uint32_t mods) override;
    void onMouseMove(int x, int y, uint32_t mods) override;
    void onWheel(int x, int y, double dy, uint32_t mods) override;
    void onKey(KeyCode key, bool down, bool repeat, uint32_t mods) override;

    void paramValueChanged(clap_id id, double value) override;
    void paramsRescanned(clap_param_rescan_flags flags) override;
    void remoteControlsChanged() override;
    void remoteControlsPageSuggested(clap_id pageId) override;

  private:
    struct Page
    {
        std::string section;
        std::string name;
        clap_id id{CLAP_INVALID_ID};
        std::array<clap_id, kRemoteSlots> params{};
    };
    struct Slot
    {
        clap_id id{CLAP_INVALID_ID};
        bool present{false};
        clap_param_info_t info{};
        double value{0};
    };

    const clap_plugin_t *plugin() const { return instance_.plugin(); }
    void readParamInfo();
    void readPages();
    void loadSlots();
    void readValues();
    ParamRange range(const Slot &s) const;
    int slotAt(int x, int y) const;
    // present and not read-only
    bool editable(int slot) const;
    void editOnce(int slot, double value);
    void endDrag();
    void movePage(int delta);

    bool observing_{false};

    std::unordered_map<clap_id, clap_param_info_t> info_;
    std::vector<Page> pages_;
    bool fallback_{false};
    int page_{0};
    std::array<Slot, kRemoteSlots> slots_;
    int selected_{0};

    RemoteViewModel painted_;

    int dragSlot_{-1};
    int dragStartY_{0};
    double dragStart_{0};
    bool dragFine_{false};
    double wheelCarry_{0};
};

} // namespace deh

#endif // DEH_APP_REMOTE_CONTROLS_VIEW_H

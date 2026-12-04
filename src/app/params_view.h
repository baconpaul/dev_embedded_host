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

#ifndef DEH_APP_PARAMS_VIEW_H
#define DEH_APP_PARAMS_VIEW_H

#include "canvas_view.h"
#include "param_tree.h"
#include "remote_controls_view.h"

#include "canvas/canvas.h"
#include "core/plugin_instance.h"

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace deh
{

struct ParamInfoField
{
    std::string label;
    std::string value;
};

struct ParamListRow
{
    ParamRow row;
    // filled only for rows in view
    std::string value;
    bool hidden{false};
};

// everything the params view draws, so it renders without a plugin
struct ParamViewModel
{
    std::string pluginName;
    std::string status;
    std::vector<ParamListRow> rows;
    // shown in the list when it has no rows
    std::string emptyText;
    double scroll{0};
    int selected{-1};

    // the selected param, empty title when none
    std::string title;
    std::string subtitle;
    std::vector<ParamInfoField> fields;
    std::string value;
    double normalised{0};
    // positions to mark on the slider, 0 when continuous or too many
    int detents{0};
    bool editable{false};
    // value_to_text and text_to_value both answer
    bool canType{false};
    bool typing{false};
    std::string typed;
    // the next key replaces the whole of typed
    bool typedSelected{false};
    bool dragging{false};
    std::string message;
    bool messageIsError{false};
};

namespace param_layout
{
constexpr int kWidth = 960;
constexpr int kHeight = 620;
constexpr int kRowHeight = 22;
constexpr int kIndent = 16;
Rect openAllButton();
Rect closeAllButton();
Rect status();
Rect list();
Rect listBody();
Rect scrollTrack();
// empty when everything fits
Rect scrollThumb(int rows, double scroll);
Rect info();
Rect slider();
// the span the slider's thumb centre travels
Rect sliderTrack();
Rect textField();
Rect defaultButton();
double maxScroll(int rows);
// the row under the point, or -1 outside the list's rows
int rowAt(int x, int y, double scroll, int rows);
} // namespace param_layout

enum ParamRegion : uint32_t
{
    kParamHeader = 1u << 0,
    kParamList = 1u << 1,
    kParamInfo = 1u << 2,
    kParamAll = kParamHeader | kParamList | kParamInfo
};

// c is the logical size times scale; regions not asked for keep their pixels
void renderParams(Canvas &c, const ParamViewModel &m, double scale = 1.0,
                  uint32_t regions = kParamAll);

// the value at fraction t along the slider
double paramSliderValue(const ParamRange &r, double t);
// the value after a slider drag of dxPixels across a track width pixels wide
double paramSliderDrag(const ParamRange &r, double start, double dxPixels, double width, bool fine);

// every param folded by module, with a slider and type-in for the one picked
class ParamsView : public CanvasView, public PluginInstance::Observer
{
  public:
    ParamsView(Platform &platform, PluginInstance &instance, std::function<void()> onClosed);
    ~ParamsView() override;

    bool open(std::string &err);
    // ends any drag or typing, then closes the window; safe to call twice
    void close();
    void hide() override;

    ParamViewModel model() const;
    int paramCount() const { return (int)params_.size(); }
    int moduleCount() const { return tree_.groupCount(); }
    // by index into the plugin's params
    void select(int param);
    int selected() const { return selected_; }
    bool setValue(double value);
    // asks the plugin to read text; false and a message when it cannot
    bool setValueFromText(const std::string &text);
    void setAllOpen(bool open);

    void paint(Canvas &canvas, double scale) override;
    void onMouseDown(int x, int y, MouseButton button, uint32_t mods, int clicks) override;
    void onMouseUp(int x, int y, MouseButton button, uint32_t mods) override;
    void onMouseMove(int x, int y, uint32_t mods) override;
    void onWheel(int x, int y, double dy, uint32_t mods) override;
    void onKey(KeyCode key, bool down, bool repeat, uint32_t mods) override;

    void paramValueChanged(clap_id id, double value) override;
    // jumps to the param the plugin's own gui began editing
    void paramGestureBegan(clap_id id) override;
    void paramsRescanned(clap_param_rescan_flags flags) override;

  private:
    struct Param
    {
        clap_param_info_t info{};
        double value{0};
    };

    const clap_plugin_t *plugin() const { return instance_.plugin(); }
    void readParams();
    void readValues();
    ParamRange range(const Param &p) const;
    bool editable(int param) const;
    std::string valueText(const Param &p, double value) const;
    bool canType(const Param &p) const;
    void setScroll(double s);
    void scrollTo(int row);
    void moveSelection(int delta);
    void startTyping();
    void stopTyping();
    void typeKey(KeyCode key, uint32_t mods);
    void endDrag();
    void invalidate(uint32_t regions);

    bool observing_{false};
    std::vector<Param> params_;
    std::unordered_map<clap_id, int> indexOf_;
    ParamTree tree_;
    double scroll_{0};
    int selected_{-1};
    std::string message_;
    bool messageIsError_{false};

    bool typing_{false};
    std::string typed_;
    bool typedSelected_{false};

    bool dragging_{false};
    int dragStartX_{0};
    double dragStart_{0};
    bool dragFine_{false};
    double wheelCarry_{0};

    bool draggingThumb_{false};
    int thumbStartY_{0};
    double thumbStartScroll_{0};

    uint32_t dirty_{kParamAll};
};

} // namespace deh

#endif // DEH_APP_PARAMS_VIEW_H

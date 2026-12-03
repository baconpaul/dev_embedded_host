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

#ifndef DEH_APP_PRESET_BROWSER_VIEW_H
#define DEH_APP_PRESET_BROWSER_VIEW_H

#include "canvas_view.h"
#include "preset_tree.h"

#include "canvas/canvas.h"
#include "core/plugin_instance.h"
#include "core/presets.h"

#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace deh
{

struct PresetInfoField
{
    std::string label;
    std::string value;
};

// everything the browser draws, so it renders without a plugin
struct PresetBrowserModel
{
    std::string pluginName;
    std::string status;
    std::string scanLabel{"Scan"};
    bool scanEnabled{true};
    PresetGrouping grouping{PresetGrouping::Path};
    std::vector<PresetRow> rows;
    // shown in the list when it has no rows
    std::string emptyText;
    double scroll{0};
    int selected{-1};
    int loaded{-1};

    // the selected preset, empty title when none
    std::string title;
    std::string subtitle;
    std::vector<PresetInfoField> fields;
    std::string description;
    bool loadEnabled{false};
    std::string message;
    bool messageIsError{false};
};

namespace preset_layout
{
constexpr int kWidth = 960;
constexpr int kHeight = 620;
constexpr int kRowHeight = 22;
constexpr int kIndent = 16;
Rect scanButton();
Rect pathButton();
Rect categoryButton();
Rect status();
Rect list();
// the rows' area inside the list
Rect listBody();
Rect scrollTrack();
// empty when everything fits
Rect scrollThumb(int rows, double scroll);
Rect info();
Rect loadButton();
double maxScroll(int rows);
// the row under the point, or -1 outside the list's rows
int rowAt(int x, int y, double scroll, int rows);
} // namespace preset_layout

enum PresetRegion : uint32_t
{
    kPresetHeader = 1u << 0,
    kPresetList = 1u << 1,
    kPresetInfo = 1u << 2,
    kPresetAll = kPresetHeader | kPresetList | kPresetInfo
};

// c is the logical size times scale; regions not asked for keep their pixels
void renderPresetBrowser(Canvas &c, const PresetBrowserModel &m, double scale = 1.0,
                         uint32_t regions = kPresetAll);
// "3 min ago" and the like, from two unix times
std::string presetAge(uint64_t then, uint64_t now);

// the bundle's presets in a host-drawn window, scanned in the background and cached
class PresetBrowserView : public CanvasView, public PluginInstance::Observer
{
  public:
    PresetBrowserView(Platform &platform, PluginInstance &instance,
                      const clap_preset_discovery_factory_t *factory, std::string cacheDir,
                      std::function<void()> onClosed);
    ~PresetBrowserView() override;

    bool open(std::string &err);
    // cancels a scan and waits for it; safe to call twice
    void close();
    void hide() override;

    PresetBrowserModel model() const;
    bool hasFactory() const { return factory_ != nullptr; }
    bool hasIndex() const { return hasIndex_; }
    bool scanning() const { return scanThread_.joinable(); }
    const presets::Index &index() const { return index_; }

    void startScan();
    void setGrouping(PresetGrouping g);
    void select(int preset);
    bool loadSelected();

    void paint(Canvas &canvas, double scale) override;
    void onMouseDown(int x, int y, MouseButton button, uint32_t mods, int clicks) override;
    void onMouseUp(int x, int y, MouseButton button, uint32_t mods) override;
    void onMouseMove(int x, int y, uint32_t mods) override;
    void onWheel(int x, int y, double dy, uint32_t mods) override;

    void presetLoaded(uint32_t kind, const std::string &location,
                      const std::string &loadKey) override;
    void presetLoadFailed(uint32_t kind, const std::string &location, const std::string &loadKey,
                          int32_t osError, const std::string &message) override;

  private:
    void scanFinished(presets::Index index);
    void stopScan();
    void rebuild();
    void setScroll(double s);
    void scrollTo(int row);
    int findPreset(uint32_t kind, const std::string &location, const std::string &loadKey) const;
    void invalidate(uint32_t regions);

    const clap_preset_discovery_factory_t *factory_;
    std::string cacheDir_;
    bool observing_{false};

    presets::Index index_;
    bool hasIndex_{false};
    bool fromCache_{false};
    PresetTree tree_;
    double scroll_{0};
    int selected_{-1};
    int loaded_{-1};
    std::string message_;
    bool messageIsError_{false};

    std::thread scanThread_;
    std::unique_ptr<presets::Progress> progress_;
    std::shared_ptr<bool> alive_{std::make_shared<bool>(true)};
    MainLoop::TimerId progressTimer_{0};

    // a load in flight, to tell whether the plugin answered it
    bool loading_{false};
    bool loadAnswered_{false};

    bool draggingThumb_{false};
    int dragStartY_{0};
    double dragStartScroll_{0};

    uint32_t dirty_{kPresetAll};
};

} // namespace deh

#endif // DEH_APP_PRESET_BROWSER_VIEW_H

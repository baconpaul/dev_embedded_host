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

#ifndef DEH_APP_HANDHELD_VIEW_H
#define DEH_APP_HANDHELD_VIEW_H

#include "canvas_view.h"
#include "handheld_layout.h"
#include "handheld_render.h"

#include "canvas/canvas.h"
#include "core/embedded/embedded_host.h"
#include "core/plugin_instance.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace deh
{

// the emulated handheld in a host-drawn window
class HandheldView : public CanvasView, public embedded::EmbeddedHost::Listener
{
  public:
    HandheldView(Platform &platform, PluginInstance &instance, std::function<void()> onClosed,
                 std::function<void()> onQuit);
    ~HandheldView() override;

    bool open(std::string &err);
    // releases what the view holds, then closes the window; safe to call twice
    void close();
    void hide() override;

    HandheldModel model() const;
    const HandheldLayout &layout() const { return layout_; }
    int menuSelected() const { return menuSelected_; }

    void paint(Canvas &canvas, double scale) override;
    void onMouseDown(int x, int y, MouseButton button, uint32_t mods, int clicks) override;
    void onMouseUp(int x, int y, MouseButton button, uint32_t mods) override;
    void onMouseMove(int x, int y, uint32_t mods) override;
    void onKey(KeyCode key, bool down, bool repeat, uint32_t mods) override;
    void onFocus(bool focused) override;

    void outputsChanged() override;
    void displayPresented(clap_id display) override;
    void focusChanged(clap_id panel, bool focused) override;

  private:
    enum Hold : uint8_t
    {
        kByKey = 1,
        kByMouse = 2
    };

    embedded::EmbeddedHost &host() { return instance_.embedded(); }
    const embedded::EmbeddedHost &host() const { return instance_.embedded(); }
    // m is sized for the device already
    void fill(HandheldModel &m) const;
    void hold(clap_id element, Hold by, bool down);
    void releaseAll(Hold by);
    void stickKey(const HandheldKey &k, bool down);
    void stickMouse(int index, int x, int y);
    // sends where keys or the mouse put the stick now
    void updateStick(int index);
    // the push switch of a stick, or CLAP_INVALID_ID
    clap_id pushSwitchOf(clap_id parent) const;
    void moveMenu(int steps);
    void toggleSuspend();
    void setMenu(bool open);
    void menuKey(const HandheldKey &k);
    void activateMenu(int index);
    void updateShake();

    std::function<void()> onQuit_;
    bool listening_{false};
    bool visible_{false};
    HandheldLayout layout_;

    std::vector<uint8_t> holds_;
    int menuSelected_{0};

    clap_id mouseButton_{CLAP_INVALID_ID};
    clap_id mousePush_{CLAP_INVALID_ID};

    // by element index: directions held by keys, and the mouse's pull
    struct StickDrive
    {
        uint8_t keys{0};
        bool mouse{false};
        double x{0}, y{0};
    };
    std::vector<StickDrive> sticks_;
    int dragStick_{-1};

    // reused each paint so a frame copies only what changed
    std::optional<HandheldModel> painted_;
    // the case drawn once per scale; the parts go over a copy of it
    Canvas case_;

    MainLoop::TimerId shakeTimer_{0};
    int shakeX_{0}, shakeY_{0};
    uint32_t shakePhase_{0};
};

} // namespace deh

#endif // DEH_APP_HANDHELD_VIEW_H

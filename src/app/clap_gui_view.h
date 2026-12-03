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

#ifndef DEH_APP_CLAP_GUI_VIEW_H
#define DEH_APP_CLAP_GUI_VIEW_H

#include "core/platform.h"
#include "core/plugin_instance.h"

#include <functional>
#include <memory>
#include <string>

namespace deh
{

// the plugin's own gui in a host window, embedded when possible, else floating
class ClapGuiView : public WindowListener, public PluginInstance::GuiHandler
{
  public:
    ClapGuiView(Platform &platform, PluginInstance &instance, std::function<void()> onClosed);
    ~ClapGuiView() override;

    bool open(std::string &err);
    // destroys the plugin gui, then the window; safe to call twice
    void close();
    bool floating() const { return floating_; }

    void onCloseRequested() override;
    void adjustSize(uint32_t &width, uint32_t &height) override;
    void onResized(uint32_t width, uint32_t height) override;

    bool requestResize(uint32_t width, uint32_t height) override;
    bool requestShow() override;
    bool requestHide() override;
    void resizeHintsChanged() override;
    void closed(bool wasDestroyed) override;

  private:
    const clap_plugin_gui_t *gui() const { return instance_.gui(); }
    const clap_plugin_t *plugin() const { return instance_.plugin(); }

    Platform &platform_;
    PluginInstance &instance_;
    std::function<void()> onClosed_;
    std::unique_ptr<Window> window_;
    bool created_{false};
    bool floating_{false};
    uint32_t width_{0}, height_{0};
    // false once destroyed, for work posted to the loop
    std::shared_ptr<bool> alive_{std::make_shared<bool>(true)};
};

} // namespace deh

#endif // DEH_APP_CLAP_GUI_VIEW_H

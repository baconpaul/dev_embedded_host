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

#ifndef DEH_APP_CANVAS_VIEW_H
#define DEH_APP_CANVAS_VIEW_H

#include "canvas/canvas.h"
#include "core/platform.h"
#include "core/plugin_instance.h"

#include <functional>
#include <memory>
#include <string>

namespace deh
{

// a host-drawn window onto one plugin, titled "<plugin> — <what>"
class CanvasView : public CanvasWindowListener
{
  public:
    // releases what the view holds, then hides the window
    virtual void hide();
    void onCloseRequested() override;

  protected:
    CanvasView(Platform &platform, PluginInstance &instance, std::function<void()> onClosed,
               std::string what);

    std::string pluginName() const;
    // creates and shows the window; err names the view on failure
    bool openWindow(uint32_t width, uint32_t height, std::string &err);
    void closeWindow() { window_.reset(); }
    void invalidateWindow();
    // true when the canvas is not the one last painted, so nothing on it can be kept
    bool canvasChanged(const Canvas &canvas, double scale);

    Platform &platform_;
    PluginInstance &instance_;
    std::unique_ptr<CanvasWindow> window_;

  private:
    std::function<void()> onClosed_;
    std::string what_;
    double paintedScale_{0};
    int paintedWidth_{0};
    int paintedHeight_{0};
};

} // namespace deh

#endif // DEH_APP_CANVAS_VIEW_H

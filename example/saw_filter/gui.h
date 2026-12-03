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

#ifndef SAW_FILTER_GUI_H
#define SAW_FILTER_GUI_H

#include "render.h"

#include <clap/clap.h>

#include <memory>

namespace sawfilter
{

class SawFilter;
class Gui;

// a native window showing the gui's canvas
class View
{
  public:
    virtual ~View() = default;
    virtual bool attach(const clap_window_t *parent) = 0;
    virtual bool show() = 0;
    virtual bool hide() = 0;
    // the canvas has new contents
    virtual void repaint() = 0;
    virtual void onTimer(clap_id) {}
    virtual void onFd(int, clap_posix_fd_flags_t) {}
};

// per platform; the window api it embeds into, or null when there is none
const char *viewApi();
std::unique_ptr<View> makeView(Gui &gui);

extern const clap_plugin_gui_t kGuiExtension;
extern const clap_plugin_timer_support_t kTimerExtension;
extern const clap_plugin_posix_fd_support_t kFdExtension;

// the platform neutral part: state, drawing and mouse handling
class Gui
{
  public:
    explicit Gui(SawFilter &plugin);
    ~Gui();

    SawFilter &plugin;
    std::unique_ptr<View> view;
    deh::Canvas canvas{kGuiWidth, kGuiHeight};

    // clap.gui's set_parent, show and hide
    bool attach(const clap_window_t *window);
    bool show() { return view && view->show(); }
    bool hide() { return view && view->hide(); }
    void onTimer(clap_id id)
    {
        if (view)
            view->onTimer(id);
    }
    void onFd(int fd, clap_posix_fd_flags_t flags)
    {
        if (view)
            view->onFd(fd, flags);
    }

    void markDirty() { dirty_ = true; }
    // pulls changes from the plugin and repaints the view if anything moved
    void tick();

    void mouseDown(int x, int y, bool doubleClick);
    void mouseDrag(int x, int y);
    void mouseUp();
    void wheel(int x, int y, double notches);

  private:
    int knobAt(int x, int y) const;

    GuiState painted_;
    bool dirty_{true};
    int drag_{-1};
    int dragStartY_{0};
    double dragStartNorm_{0};
};

} // namespace sawfilter

#endif // SAW_FILTER_GUI_H

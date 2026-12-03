#ifndef SAW_FILTER_GUI_H
#define SAW_FILTER_GUI_H

#include "render.h"

#include <clap/clap.h>

#include <memory>

namespace sawfilter
{

struct SawFilter;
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

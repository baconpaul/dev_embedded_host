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

#ifndef DEH_CORE_PLATFORM_H
#define DEH_CORE_PLATFORM_H

#include "canvas/canvas.h"
#include "keys.h"

#include <clap/ext/gui.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace deh
{

// the main thread's loop: timers, fds and work posted from other threads
class MainLoop
{
  public:
    using TimerId = uint32_t;
    // flags are clap_posix_fd_flags_t
    using FdCallback = std::function<void(uint32_t flags)>;

    virtual ~MainLoop() = default;

    virtual TimerId addTimer(uint32_t periodMs, std::function<void()> fn) = 0;
    virtual void removeTimer(TimerId id) = 0;

    virtual bool addFd(int fd, uint32_t flags, FdCallback fn) = 0;
    virtual bool modifyFd(int fd, uint32_t flags) = 0;
    virtual bool removeFd(int fd) = 0;

    // safe from any thread except the audio thread, which must not allocate
    virtual void post(std::function<void()> fn) = 0;

    virtual void run() = 0;
    virtual void quit() = 0;
    virtual bool isMainThread() const = 0;
};

struct WindowSpec
{
    std::string title;
    uint32_t width{400};
    uint32_t height{300};
    bool resizable{false};
    // a canvas window's canvas has the display's pixels, not one per logical unit
    bool highResolution{false};
};

// sizes are in the units the platform's clap window api uses
class WindowListener
{
  public:
    virtual ~WindowListener() = default;
    // the user asked to close; the listener decides whether and when to close
    virtual void onCloseRequested() {}
    // during a user resize; may change the proposed content size
    virtual void adjustSize(uint32_t &width, uint32_t &height) {}
    virtual void onResized(uint32_t width, uint32_t height) {}
};

class Window
{
  public:
    virtual ~Window() = default;

    virtual void setTitle(const std::string &title) = 0;
    virtual void setContentSize(uint32_t width, uint32_t height) = 0;
    virtual void contentSize(uint32_t &width, uint32_t &height) const = 0;
    virtual void setResizable(bool resizable) = 0;
    virtual void show() = 0;
    virtual void hide() = 0;
    // the content area as a clap parent or transient window
    virtual clap_window_t clapWindow() const = 0;
};

// a host-drawn window; coordinates are logical units from the top left, main thread only
class CanvasWindowListener
{
  public:
    virtual ~CanvasWindowListener() = default;
    // draw the whole frame at content size times scale; scale is 1 without highResolution
    virtual void paint(Canvas &canvas, double scale) = 0;
    // clicks counts 1, 2, ... for multi clicks
    virtual void onMouseDown(int x, int y, MouseButton button, uint32_t mods, int clicks) {}
    virtual void onMouseUp(int x, int y, MouseButton button, uint32_t mods) {}
    // with or without a button held; a drag keeps reporting outside the window
    virtual void onMouseMove(int x, int y, uint32_t mods) {}
    // notches, positive away from the user; trackpads give fractions
    virtual void onWheel(int x, int y, double dy, uint32_t mods) {}
    // repeat is true for auto repeat presses; keys held on focus loss are released first
    virtual void onKey(KeyCode key, bool down, bool repeat, uint32_t mods) {}
    virtual void onFocus(bool focused) {}
    // the user asked to close; the listener decides whether and when to close
    virtual void onCloseRequested() {}
    virtual void onResized(uint32_t width, uint32_t height) {}
};

class CanvasWindow
{
  public:
    virtual ~CanvasWindow() = default;

    virtual void setTitle(const std::string &title) = 0;
    virtual void setContentSize(uint32_t width, uint32_t height) = 0;
    virtual void contentSize(uint32_t &width, uint32_t &height) const = 0;
    virtual void show() = 0;
    virtual void hide() = 0;
    // asks for paint on a later loop turn; any number of calls before then give one paint
    virtual void invalidate() = 0;
};

class Platform
{
  public:
    virtual ~Platform() = default;

    virtual MainLoop &loop() = 0;
    virtual const char *clapWindowApi() const = 0;
    // whether clap_plugin_gui.set_scale applies to this window api
    virtual bool usesPhysicalPixels() const = 0;
    virtual double displayScale() const { return 1.0; }
    virtual std::unique_ptr<Window> createWindow(const WindowSpec &spec,
                                                 WindowListener *listener) = 0;
    // null when the display cannot show XRGB8888
    virtual std::unique_ptr<CanvasWindow> createCanvasWindow(const WindowSpec &spec,
                                                             CanvasWindowListener *listener) = 0;
    // called on the main thread when the os or the user asks the app to quit
    virtual void setQuitHandler(std::function<void()> fn) = 0;
};

} // namespace deh

#endif // DEH_CORE_PLATFORM_H

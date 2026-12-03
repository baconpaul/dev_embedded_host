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

#include "gui.h"

#include "saw_filter.h"

#include <X11/Xlib.h>
#include <X11/Xutil.h>

namespace sawfilter
{

namespace
{
constexpr uint32_t kRepaintMs = 33;
constexpr Time kDoubleClickMs = 300;

XErrorHandler previousErrorHandler = nullptr;

// the default handler exits the process, host and all
int ignoreBadWindow(Display *dpy, XErrorEvent *e)
{
    if (e->error_code == BadWindow)
        return 0;
    return previousErrorHandler ? previousErrorHandler(dpy, e) : 0;
}

class X11View : public View
{
  public:
    explicit X11View(Gui &gui) : gui_(gui) {}

    ~X11View() override
    {
        auto &p = gui_.plugin;
        if (timerId_ != CLAP_INVALID_ID && p.hostTimer())
            p.hostTimer()->unregister_timer(p.host(), timerId_);
        if (fdRegistered_ && p.hostFd())
            p.hostFd()->unregister_fd(p.host(), ConnectionNumber(dpy_));
        if (!dpy_)
            return;
        if (image_) {
            // the pixels belong to the canvas
            image_->data = nullptr;
            XDestroyImage(image_);
        }
        if (gc_)
            XFreeGC(dpy_, gc_);
        XEvent e;
        if (win_ && XCheckTypedWindowEvent(dpy_, win_, DestroyNotify, &e))
            win_ = 0;
        if (win_) {
            // the host may have destroyed its window, and ours with it, since we last looked
            XSync(dpy_, False);
            previousErrorHandler = XSetErrorHandler(ignoreBadWindow);
            XDestroyWindow(dpy_, win_);
            XSync(dpy_, False);
            XSetErrorHandler(previousErrorHandler);
            previousErrorHandler = nullptr;
        }
        XCloseDisplay(dpy_);
    }

    bool attach(const clap_window_t *parent) override
    {
        auto &p = gui_.plugin;
        // a connection of our own, so our events never pass through the host's queue
        dpy_ = XOpenDisplay(nullptr);
        if (!dpy_) {
            p.log(CLAP_LOG_ERROR, "saw filter: could not open the X display");
            return false;
        }
        int screen = DefaultScreen(dpy_);
        Visual *visual = DefaultVisual(dpy_, screen);
        int depth = DefaultDepth(dpy_, screen);
        if (depth < 24 || visual->c_class != TrueColor || visual->red_mask != 0xff0000) {
            p.log(CLAP_LOG_ERROR, "saw filter: needs a 24 bit TrueColor X visual");
            return false;
        }
        win_ = XCreateSimpleWindow(dpy_, (Window)parent->x11, 0, 0, kGuiWidth, kGuiHeight, 0, 0,
                                   BlackPixel(dpy_, screen));
        XSelectInput(dpy_, win_,
                     ExposureMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask |
                         StructureNotifyMask);
        gc_ = XCreateGC(dpy_, win_, 0, nullptr);
        auto &c = gui_.canvas;
        image_ = XCreateImage(dpy_, visual, (unsigned)depth, ZPixmap, 0,
                              reinterpret_cast<char *>(c.data()), (unsigned)c.width(),
                              (unsigned)c.height(), 32, c.strideBytes());
        if (!image_) {
            p.log(CLAP_LOG_ERROR, "saw filter: XCreateImage failed");
            return false;
        }
        // canvas words are native endian, and every platform we build for is little endian
        image_->byte_order = LSBFirst;

        if (p.hostFd() &&
            p.hostFd()->register_fd(p.host(), ConnectionNumber(dpy_), CLAP_POSIX_FD_READ))
            fdRegistered_ = true;
        if (!p.hostTimer() || !p.hostTimer()->register_timer(p.host(), kRepaintMs, &timerId_))
            timerId_ = CLAP_INVALID_ID;
        if (!fdRegistered_ || timerId_ == CLAP_INVALID_ID)
            p.log(CLAP_LOG_WARNING, "saw filter: the host lacks posix-fd-support or "
                                    "timer-support; the gui will not update by itself");
        XFlush(dpy_);
        return true;
    }

    bool show() override
    {
        if (!win_)
            return false;
        XMapWindow(dpy_, win_);
        XFlush(dpy_);
        return true;
    }

    bool hide() override
    {
        if (!win_)
            return false;
        XUnmapWindow(dpy_, win_);
        XFlush(dpy_);
        return true;
    }

    void repaint() override
    {
        if (!win_)
            return;
        XPutImage(dpy_, win_, gc_, image_, 0, 0, 0, 0, (unsigned)gui_.canvas.width(),
                  (unsigned)gui_.canvas.height());
        XFlush(dpy_);
    }

    void onTimer(clap_id) override
    {
        // without an fd watch the timer is all that reads our connection
        pump();
        gui_.tick();
    }

    void onFd(int, clap_posix_fd_flags_t) override { pump(); }

  private:
    void pump()
    {
        while (XPending(dpy_)) {
            XEvent e;
            XNextEvent(dpy_, &e);
            switch (e.type) {
            case DestroyNotify:
                // the host destroyed its window, which took ours with it
                if (e.xdestroywindow.window == win_)
                    win_ = 0;
                break;
            case Expose:
                if (e.xexpose.count == 0)
                    repaint();
                break;
            case ButtonPress:
                if (e.xbutton.button == Button1) {
                    bool twice = e.xbutton.time - lastClick_ < kDoubleClickMs;
                    lastClick_ = twice ? 0 : e.xbutton.time;
                    gui_.mouseDown(e.xbutton.x, e.xbutton.y, twice);
                } else if (e.xbutton.button == Button4 || e.xbutton.button == Button5) {
                    gui_.wheel(e.xbutton.x, e.xbutton.y, e.xbutton.button == Button4 ? 1 : -1);
                }
                break;
            case ButtonRelease:
                if (e.xbutton.button == Button1)
                    gui_.mouseUp();
                break;
            case MotionNotify:
                // only the newest position of a drag matters
                while (XCheckTypedWindowEvent(dpy_, win_, MotionNotify, &e)) {
                }
                gui_.mouseDrag(e.xmotion.x, e.xmotion.y);
                break;
            default:
                break;
            }
        }
    }

    Gui &gui_;
    Display *dpy_{nullptr};
    Window win_{0};
    GC gc_{nullptr};
    XImage *image_{nullptr};
    bool fdRegistered_{false};
    clap_id timerId_{CLAP_INVALID_ID};
    Time lastClick_{0};
};
} // namespace

const char *viewApi()
{
    return CLAP_WINDOW_API_X11;
}

std::unique_ptr<View> makeView(Gui &gui)
{
    return std::make_unique<X11View>(gui);
}

} // namespace sawfilter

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

#include "x11_platform.h"

#include "core/poll_main_loop.h"
#include "platform/key_maps.h"

#include <clap/ext/posix-fd-support.h>

#include <X11/XKBlib.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>

#ifdef DEH_HAVE_XSHM
#include <X11/extensions/XShm.h>
#include <sys/ipc.h>
#include <sys/shm.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <unistd.h>
#include <vector>

namespace deh
{
namespace
{

constexpr const char *kClassName = "dev_embedded_host";

// xlib's default handler exits, and a plugin's mistake should not take the host with it
int onXError(Display *d, XErrorEvent *e)
{
    char text[128];
    XGetErrorText(d, e->error_code, text, sizeof(text));
    std::fprintf(stderr, "[host] x error: %s (request %d.%d)\n", text, e->request_code,
                 e->minor_code);
    return 0;
}

#ifdef DEH_HAVE_XSHM
// a remote display refuses the attach; set while one is in flight
int gShmOpcode = 0;
bool gShmAttachFailed = false;

int onShmAttachError(Display *d, XErrorEvent *e)
{
    if (e->request_code == gShmOpcode) {
        gShmAttachFailed = true;
        return 0;
    }
    return onXError(d, e);
}
#endif

// left, middle or right; false for the wheel and extra buttons
bool mouseButton(unsigned button, MouseButton &out)
{
    switch (button) {
    case Button1:
        out = MouseButton::Left;
        return true;
    case Button2:
        out = MouseButton::Middle;
        return true;
    case Button3:
        out = MouseButton::Right;
        return true;
    default:
        return false;
    }
}

void applySizeHints(Display *dpy, ::Window win, bool resizable, uint32_t width, uint32_t height)
{
    XSizeHints *h = XAllocSizeHints();
    if (!resizable) {
        h->flags = PMinSize | PMaxSize;
        h->min_width = h->max_width = (int)width;
        h->min_height = h->max_height = (int)height;
    }
    XSetWMNormalHints(dpy, win, h);
    XFree(h);
}

class X11Platform;

class X11CanvasWindow : public CanvasWindow
{
  public:
    X11CanvasWindow(X11Platform &platform, const WindowSpec &spec, CanvasWindowListener *listener);
    ~X11CanvasWindow() override;
    bool ok() const { return image_ != nullptr; }

    void setTitle(const std::string &title) override;
    void setContentSize(uint32_t width, uint32_t height) override;
    void contentSize(uint32_t &width, uint32_t &height) const override
    {
        width = (uint32_t)canvas_.width();
        height = (uint32_t)canvas_.height();
    }
    void show() override;
    void hide() override;
    void invalidate() override { dirty_ = true; }

    ::Window id() const { return win_; }
    void handle(XEvent &e);
    void paintIfDirty();

  private:
    void makeImage(int width, int height);
    bool makeShmImage(Visual *visual, int depth, int width, int height);
    void dropImage();
    void blit();
    void resized(int width, int height);
    void releaseKeys();
    static uint32_t mods(unsigned state);

    X11Platform &platform_;
    Display *dpy_;
    ::Window win_{0};
    GC gc_{nullptr};
    XImage *image_{nullptr};
#ifdef DEH_HAVE_XSHM
    XShmSegmentInfo shm_{};
#endif
    CanvasWindowListener *listener_;
    Canvas canvas_;
    bool resizable_;
    bool dirty_{true};
    bool mapped_{false};
    KeyTracker keys_;
    Time lastClickTime_{0};
    unsigned lastClickButton_{0};
    int lastClickX_{0}, lastClickY_{0}, clicks_{0};
};

class X11Window : public Window
{
  public:
    X11Window(X11Platform &platform, const WindowSpec &spec, WindowListener *listener);
    ~X11Window() override;

    void setTitle(const std::string &title) override;
    void setContentSize(uint32_t width, uint32_t height) override;
    void contentSize(uint32_t &width, uint32_t &height) const override
    {
        width = width_;
        height = height_;
    }
    void setResizable(bool resizable) override;
    void show() override;
    void hide() override;
    clap_window_t clapWindow() const override
    {
        clap_window_t w{};
        w.api = CLAP_WINDOW_API_X11;
        w.x11 = (clap_xwnd)win_;
        return w;
    }

    ::Window id() const { return win_; }
    WindowListener *listener() const { return listener_; }
    void configured(uint32_t width, uint32_t height)
    {
        pendingWidth_ = width;
        pendingHeight_ = height;
        pending_ = true;
    }
    bool hasPendingResize() const { return pending_; }
    void deliverResize();

  private:
    X11Platform &platform_;
    Display *dpy_;
    ::Window win_{0};
    WindowListener *listener_;
    uint32_t width_, height_;
    bool resizable_;
    bool pending_{false};
    uint32_t pendingWidth_{0}, pendingHeight_{0};
};

class X11Platform : public Platform
{
  public:
    ~X11Platform() override
    {
        loop_.setBeforeWait({});
        if (!dpy_)
            return;
        loop_.removeFd(ConnectionNumber(dpy_));
        XCloseDisplay(dpy_);
    }

    bool init()
    {
        XInitThreads();
        dpy_ = XOpenDisplay(nullptr);
        if (!dpy_) {
            const char *name = std::getenv("DISPLAY");
            std::fprintf(stderr, "[host] could not open the X display '%s'\n", name ? name : "");
            return false;
        }
        XSetErrorHandler(onXError);
        // repeats arrive as presses alone; the release peek in handle() covers servers without it
        Bool detectable = False;
        XkbSetDetectableAutoRepeat(dpy_, True, &detectable);
        // evdev numbering puts Up at 111; anything else falls back to keysyms
        evdevKeycodes_ = XKeysymToKeycode(dpy_, XK_Up) == 111;
#ifdef DEH_HAVE_XSHM
        int firstEvent = 0, firstError = 0;
        shmUsable_ = XShmQueryExtension(dpy_) &&
                     XQueryExtension(dpy_, "MIT-SHM", &gShmOpcode, &firstEvent, &firstError);
#endif
        wmProtocols_ = XInternAtom(dpy_, "WM_PROTOCOLS", False);
        wmDelete_ = XInternAtom(dpy_, "WM_DELETE_WINDOW", False);
        netWmName_ = XInternAtom(dpy_, "_NET_WM_NAME", False);
        netWmPid_ = XInternAtom(dpy_, "_NET_WM_PID", False);
        utf8_ = XInternAtom(dpy_, "UTF8_STRING", False);
        loop_.addFd(ConnectionNumber(dpy_), CLAP_POSIX_FD_READ, [this](uint32_t) { pump(); });
        // xlib may have queued events while reading replies, which poll would never see
        loop_.setBeforeWait([this] { return pump(); });
        return true;
    }

    MainLoop &loop() override { return loop_; }
    const char *clapWindowApi() const override { return CLAP_WINDOW_API_X11; }
    bool usesPhysicalPixels() const override { return true; }
    double displayScale() const override { return 1.0; }

    std::unique_ptr<Window> createWindow(const WindowSpec &spec, WindowListener *listener) override
    {
        auto w = std::make_unique<X11Window>(*this, spec, listener);
        windows_[w->id()] = w.get();
        return w;
    }

    std::unique_ptr<CanvasWindow> createCanvasWindow(const WindowSpec &spec,
                                                     CanvasWindowListener *listener) override
    {
        auto w = std::make_unique<X11CanvasWindow>(*this, spec, listener);
        if (!w->ok())
            return nullptr;
        canvasWindows_[w->id()] = w.get();
        return w;
    }

    // x11 has no application quit request; signals reach the app directly
    void setQuitHandler(std::function<void()>) override {}

    Display *display() const { return dpy_; }
    KeyCode keyFor(XKeyEvent &e) const
    {
        return evdevKeycodes_ ? keyFromX11Keycode(e.keycode)
                              : keyFromX11Keysym((uint32_t)XLookupKeysym(&e, 0));
    }

#ifdef DEH_HAVE_XSHM
    bool shmUsable() const { return shmUsable_; }
    // false, and no more tries, when the server cannot see our memory
    bool attachShm(XShmSegmentInfo *info)
    {
        gShmAttachFailed = false;
        auto previous = XSetErrorHandler(onShmAttachError);
        XShmAttach(dpy_, info);
        XSync(dpy_, False);
        XSetErrorHandler(previous);
        if (gShmAttachFailed)
            shmUsable_ = false;
        return !gShmAttachFailed;
    }
#endif
    Atom wmDelete() const { return wmDelete_; }
    Atom wmProtocols() const { return wmProtocols_; }
    void forget(::Window id)
    {
        windows_.erase(id);
        canvasWindows_.erase(id);
    }

    ::Window createTopLevel(uint32_t width, uint32_t height, long eventMask)
    {
        int screen = DefaultScreen(dpy_);
        XSetWindowAttributes a{};
        a.background_pixel = BlackPixel(dpy_, screen);
        a.event_mask = eventMask;
        ::Window win =
            XCreateWindow(dpy_, RootWindow(dpy_, screen), 0, 0, width, height, 0, CopyFromParent,
                          InputOutput, CopyFromParent, CWBackPixel | CWEventMask, &a);
        Atom del = wmDelete_;
        XSetWMProtocols(dpy_, win, &del, 1);

        XClassHint *cls = XAllocClassHint();
        cls->res_name = const_cast<char *>(kClassName);
        cls->res_class = const_cast<char *>(kClassName);
        XSetClassHint(dpy_, win, cls);
        XFree(cls);

        XWMHints *hints = XAllocWMHints();
        hints->flags = InputHint | StateHint;
        hints->input = True;
        hints->initial_state = NormalState;
        XSetWMHints(dpy_, win, hints);
        XFree(hints);

        long pid = getpid();
        XChangeProperty(dpy_, win, netWmPid_, XA_CARDINAL, 32, PropModeReplace,
                        reinterpret_cast<unsigned char *>(&pid), 1);
        return win;
    }

    void setTitle(::Window win, const std::string &title)
    {
        XStoreName(dpy_, win, title.c_str());
        XChangeProperty(dpy_, win, netWmName_, utf8_, 8, PropModeReplace,
                        reinterpret_cast<const unsigned char *>(title.data()), (int)title.size());
        XFlush(dpy_);
    }

  private:
    X11Window *find(::Window id)
    {
        auto it = windows_.find(id);
        return it == windows_.end() ? nullptr : it->second;
    }

    X11CanvasWindow *findCanvas(::Window id)
    {
        auto it = canvasWindows_.find(id);
        return it == canvasWindows_.end() ? nullptr : it->second;
    }

    bool pump()
    {
        bool any = false;
        while (XPending(dpy_)) {
            XEvent e;
            XNextEvent(dpy_, &e);
            any = true;
            dispatch(e);
        }
        // a drag sends a stream of configures; only the last size matters
        std::vector<::Window> resized;
        for (auto &[id, w] : windows_)
            if (w->hasPendingResize())
                resized.push_back(id);
        for (auto id : resized)
            if (auto *w = find(id))
                w->deliverResize();
        std::vector<::Window> canvases;
        for (auto &[id, w] : canvasWindows_)
            canvases.push_back(id);
        for (auto id : canvases)
            if (auto *w = findCanvas(id))
                w->paintIfDirty();
        // a paint's XSync may have queued events that poll will not see
        return any || XEventsQueued(dpy_, QueuedAlready) > 0;
    }

    void dispatch(XEvent &e)
    {
        if (auto *c = findCanvas(e.xany.window)) {
            c->handle(e);
            return;
        }
        auto *w = find(e.xany.window);
        if (!w)
            return;
        switch (e.type) {
        case ConfigureNotify:
            w->configured((uint32_t)e.xconfigure.width, (uint32_t)e.xconfigure.height);
            break;
        case ClientMessage:
            if (e.xclient.message_type == wmProtocols_ && (Atom)e.xclient.data.l[0] == wmDelete_)
                if (auto *l = w->listener())
                    l->onCloseRequested();
            break;
        default:
            break;
        }
    }

    PollMainLoop loop_;
    Display *dpy_{nullptr};
    Atom wmProtocols_{0}, wmDelete_{0}, netWmName_{0}, netWmPid_{0}, utf8_{0};
    std::map<::Window, X11Window *> windows_;
    std::map<::Window, X11CanvasWindow *> canvasWindows_;
    bool evdevKeycodes_{false};
#ifdef DEH_HAVE_XSHM
    bool shmUsable_{false};
#endif
};

constexpr Time kDoubleClickMs = 400;
constexpr int kDoubleClickSlop = 4;

X11CanvasWindow::X11CanvasWindow(X11Platform &platform, const WindowSpec &spec,
                                 CanvasWindowListener *listener)
    : platform_(platform), dpy_(platform.display()), listener_(listener),
      canvas_((int)std::max(spec.width, 1u), (int)std::max(spec.height, 1u)),
      resizable_(spec.resizable)
{
    win_ = platform_.createTopLevel((uint32_t)canvas_.width(), (uint32_t)canvas_.height(),
                                    StructureNotifyMask | ExposureMask | KeyPressMask |
                                        KeyReleaseMask | ButtonPressMask | ButtonReleaseMask |
                                        PointerMotionMask | FocusChangeMask);
    platform_.setTitle(win_, spec.title);
    applySizeHints(dpy_, win_, resizable_, (uint32_t)canvas_.width(), (uint32_t)canvas_.height());
    gc_ = XCreateGC(dpy_, win_, 0, nullptr);
    makeImage(canvas_.width(), canvas_.height());
}

X11CanvasWindow::~X11CanvasWindow()
{
    platform_.forget(win_);
    dropImage();
    if (gc_)
        XFreeGC(dpy_, gc_);
    XDestroyWindow(dpy_, win_);
    XFlush(dpy_);
}

void X11CanvasWindow::makeImage(int width, int height)
{
    dropImage();
    int screen = DefaultScreen(dpy_);
    Visual *visual = DefaultVisual(dpy_, screen);
    int depth = DefaultDepth(dpy_, screen);
    if (depth < 24 || visual->c_class != TrueColor || visual->red_mask != 0xff0000) {
        std::fprintf(stderr, "[host] canvas windows need a 24 bit TrueColor X visual\n");
        canvas_.resize(width, height);
        return;
    }
    if (makeShmImage(visual, depth, width, height))
        return;
    canvas_.resize(width, height);
    image_ = XCreateImage(dpy_, visual, (unsigned)depth, ZPixmap, 0,
                          reinterpret_cast<char *>(canvas_.data()), (unsigned)canvas_.width(),
                          (unsigned)canvas_.height(), 32, canvas_.strideBytes());
    // canvas words are native endian, and every platform we build for is little endian
    if (image_)
        image_->byte_order = LSBFirst;
}

bool X11CanvasWindow::makeShmImage(Visual *visual, int depth, int width, int height)
{
#ifdef DEH_HAVE_XSHM
    if (!platform_.shmUsable())
        return false;
    // the image keeps a pointer to shm_ for XShmPutImage
    shm_ = {};
    XImage *img = XShmCreateImage(dpy_, visual, (unsigned)depth, ZPixmap, nullptr, &shm_,
                                  (unsigned)width, (unsigned)height);
    if (!img)
        return false;
    // the server reads the words as they lie, so they must match the canvas layout
    if (img->bits_per_pixel != 32 || img->byte_order != LSBFirst) {
        XDestroyImage(img);
        return false;
    }
    shm_.shmid =
        shmget(IPC_PRIVATE, (size_t)img->bytes_per_line * (size_t)img->height, IPC_CREAT | 0600);
    if (shm_.shmid < 0) {
        XDestroyImage(img);
        shm_ = {};
        return false;
    }
    auto *addr = static_cast<char *>(shmat(shm_.shmid, nullptr, 0));
    if (addr == reinterpret_cast<char *>(-1)) {
        shmctl(shm_.shmid, IPC_RMID, nullptr);
        XDestroyImage(img);
        shm_ = {};
        return false;
    }
    shm_.shmaddr = addr;
    shm_.readOnly = False;
    bool attached = platform_.attachShm(&shm_);
    // attachShm synced, so the server holds its own attach and the id can go now
    shmctl(shm_.shmid, IPC_RMID, nullptr);
    if (!attached) {
        shmdt(addr);
        XDestroyImage(img);
        shm_ = {};
        return false;
    }
    img->data = addr;
    image_ = img;
    canvas_ = Canvas(reinterpret_cast<uint32_t *>(addr), width, height, img->bytes_per_line);
    return true;
#else
    return false;
#endif
}

void X11CanvasWindow::dropImage()
{
    if (!image_)
        return;
#ifdef DEH_HAVE_XSHM
    if (shm_.shmaddr) {
        XShmDetach(dpy_, &shm_);
        // the server must be done with the pixels before they go
        XSync(dpy_, False);
        canvas_ = Canvas();
        shmdt(shm_.shmaddr);
        shm_ = {};
    }
#endif
    // the pixels belong to the canvas or the segment
    image_->data = nullptr;
    XDestroyImage(image_);
    image_ = nullptr;
}

void X11CanvasWindow::setTitle(const std::string &title)
{
    platform_.setTitle(win_, title);
}

void X11CanvasWindow::setContentSize(uint32_t width, uint32_t height)
{
    width = std::max(width, 1u);
    height = std::max(height, 1u);
    if (!resizable_)
        applySizeHints(dpy_, win_, resizable_, width, height);
    XResizeWindow(dpy_, win_, width, height);
    XFlush(dpy_);
    resized((int)width, (int)height);
}

void X11CanvasWindow::show()
{
    XMapRaised(dpy_, win_);
    XFlush(dpy_);
}

void X11CanvasWindow::hide()
{
    releaseKeys();
    XUnmapWindow(dpy_, win_);
    XFlush(dpy_);
}

void X11CanvasWindow::resized(int width, int height)
{
    if (width == canvas_.width() && height == canvas_.height())
        return;
    makeImage(width, height);
    dirty_ = true;
    if (listener_)
        listener_->onResized((uint32_t)width, (uint32_t)height);
}

void X11CanvasWindow::blit()
{
    if (!image_ || !mapped_)
        return;
#ifdef DEH_HAVE_XSHM
    if (shm_.shmaddr) {
        XShmPutImage(dpy_, win_, gc_, image_, 0, 0, 0, 0, (unsigned)canvas_.width(),
                     (unsigned)canvas_.height(), False);
        // the next paint writes the same memory the server is reading
        XSync(dpy_, False);
        return;
    }
#endif
    XPutImage(dpy_, win_, gc_, image_, 0, 0, 0, 0, (unsigned)canvas_.width(),
              (unsigned)canvas_.height());
    XFlush(dpy_);
}

void X11CanvasWindow::paintIfDirty()
{
    if (!dirty_ || !mapped_)
        return;
    dirty_ = false;
    canvas_.resetClip();
    if (listener_)
        listener_->paint(canvas_, 1.0);
    blit();
}

void X11CanvasWindow::releaseKeys()
{
    auto *l = listener_;
    keys_.releaseAll([l](KeyCode k) {
        if (l)
            l->onKey(k, false, false, 0);
    });
}

uint32_t X11CanvasWindow::mods(unsigned state)
{
    uint32_t m = 0;
    if (state & ShiftMask)
        m |= kModShift;
    if (state & ControlMask)
        m |= kModControl;
    if (state & Mod1Mask)
        m |= kModAlt;
    if (state & Mod4Mask)
        m |= kModCommand;
    return m;
}

void X11CanvasWindow::handle(XEvent &e)
{
    auto *l = listener_;
    switch (e.type) {
    case MapNotify:
        mapped_ = true;
        dirty_ = true;
        break;
    case UnmapNotify:
        mapped_ = false;
        break;
    case ConfigureNotify:
        resized(e.xconfigure.width, e.xconfigure.height);
        break;
    case Expose:
        if (e.xexpose.count == 0 && !dirty_)
            blit();
        break;
    case ClientMessage:
        if (e.xclient.message_type == platform_.wmProtocols() &&
            (Atom)e.xclient.data.l[0] == platform_.wmDelete() && l)
            l->onCloseRequested();
        break;
    case FocusIn:
        if (l)
            l->onFocus(true);
        break;
    case FocusOut:
        releaseKeys();
        if (l)
            l->onFocus(false);
        break;
    case KeyPress: {
        auto k = platform_.keyFor(e.xkey);
        if (k == KeyCode::Unknown)
            break;
        // detectable auto repeat sends a held key as presses alone
        bool repeat = keys_.press(k);
        if (l)
            l->onKey(k, true, repeat, mods(e.xkey.state));
        break;
    }
    case KeyRelease: {
        auto k = platform_.keyFor(e.xkey);
        if (k == KeyCode::Unknown)
            break;
        // classic auto repeat: a release and a press with the same time
        if (XEventsQueued(dpy_, QueuedAfterReading)) {
            XEvent next;
            XPeekEvent(dpy_, &next);
            if (next.type == KeyPress && next.xkey.window == e.xkey.window &&
                next.xkey.time == e.xkey.time && next.xkey.keycode == e.xkey.keycode) {
                XNextEvent(dpy_, &next);
                if (l)
                    l->onKey(k, true, true, mods(next.xkey.state));
                break;
            }
        }
        if (keys_.release(k) && l)
            l->onKey(k, false, false, mods(e.xkey.state));
        break;
    }
    case ButtonPress: {
        auto &b = e.xbutton;
        XSetInputFocus(dpy_, win_, RevertToParent, b.time);
        if (b.button == Button4 || b.button == Button5) {
            if (l)
                l->onWheel(b.x, b.y, b.button == Button4 ? 1.0 : -1.0, mods(b.state));
            break;
        }
        MouseButton button;
        if (!mouseButton(b.button, button))
            break;
        bool again = b.button == lastClickButton_ && b.time - lastClickTime_ < kDoubleClickMs &&
                     std::abs(b.x - lastClickX_) <= kDoubleClickSlop &&
                     std::abs(b.y - lastClickY_) <= kDoubleClickSlop;
        clicks_ = again ? clicks_ + 1 : 1;
        lastClickButton_ = b.button;
        lastClickTime_ = b.time;
        lastClickX_ = b.x;
        lastClickY_ = b.y;
        if (l)
            l->onMouseDown(b.x, b.y, button, mods(b.state), clicks_);
        break;
    }
    case ButtonRelease: {
        auto &b = e.xbutton;
        MouseButton button;
        if (!mouseButton(b.button, button))
            break;
        if (l)
            l->onMouseUp(b.x, b.y, button, mods(b.state));
        break;
    }
    case MotionNotify:
        // only the newest position matters, but never one from after a release or press
        while (XEventsQueued(dpy_, QueuedAfterReading)) {
            XEvent next;
            XPeekEvent(dpy_, &next);
            if (next.type != MotionNotify || next.xmotion.window != win_)
                break;
            XNextEvent(dpy_, &e);
        }
        if (l)
            l->onMouseMove(e.xmotion.x, e.xmotion.y, mods(e.xmotion.state));
        break;
    default:
        break;
    }
}

X11Window::X11Window(X11Platform &platform, const WindowSpec &spec, WindowListener *listener)
    : platform_(platform), dpy_(platform.display()), listener_(listener),
      width_(std::max(spec.width, 1u)), height_(std::max(spec.height, 1u)),
      resizable_(spec.resizable)
{
    win_ = platform_.createTopLevel(width_, height_, StructureNotifyMask);
    setTitle(spec.title);
    applySizeHints(dpy_, win_, resizable_, width_, height_);
    // the plugin reparents into this from its own connection, so it must exist on the server
    XSync(dpy_, False);
}

X11Window::~X11Window()
{
    platform_.forget(win_);
    XDestroyWindow(dpy_, win_);
    XFlush(dpy_);
}

void X11Window::setTitle(const std::string &title)
{
    platform_.setTitle(win_, title);
}

void X11Window::setContentSize(uint32_t width, uint32_t height)
{
    width_ = std::max(width, 1u);
    height_ = std::max(height, 1u);
    // a fixed window's hints must move first or the window manager clamps the resize
    if (!resizable_)
        applySizeHints(dpy_, win_, resizable_, width_, height_);
    XResizeWindow(dpy_, win_, width_, height_);
    XFlush(dpy_);
}

void X11Window::setResizable(bool resizable)
{
    resizable_ = resizable;
    applySizeHints(dpy_, win_, resizable_, width_, height_);
    XFlush(dpy_);
}

void X11Window::show()
{
    XMapRaised(dpy_, win_);
    XFlush(dpy_);
}

void X11Window::hide()
{
    XUnmapWindow(dpy_, win_);
    XFlush(dpy_);
}

void X11Window::deliverResize()
{
    pending_ = false;
    uint32_t w = std::max(pendingWidth_, 1u), h = std::max(pendingHeight_, 1u);
    if (w == width_ && h == height_)
        return;
    uint32_t aw = w, ah = h;
    if (listener_)
        listener_->adjustSize(aw, ah);
    width_ = std::max(aw, 1u);
    height_ = std::max(ah, 1u);
    if (width_ != w || height_ != h) {
        XResizeWindow(dpy_, win_, width_, height_);
        XFlush(dpy_);
    }
    if (listener_)
        listener_->onResized(width_, height_);
}

} // namespace

std::unique_ptr<Platform> makeX11Platform()
{
    auto p = std::make_unique<X11Platform>();
    if (!p->init())
        return nullptr;
    return p;
}

} // namespace deh

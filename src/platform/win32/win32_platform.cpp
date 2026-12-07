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

#include "win32_platform.h"

#include "win32_util.h"

#include "platform/key_maps.h"

#include <windowsx.h>

#include <mmsystem.h>
#include <shellscalingapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <vector>

namespace deh
{
namespace
{

constexpr const wchar_t *kLoopClass = L"dev_embedded_host_loop";
constexpr const wchar_t *kClapClass = L"dev_embedded_host_clap";
constexpr const wchar_t *kCanvasClass = L"dev_embedded_host_canvas";
constexpr UINT kPostMessage = WM_APP + 1;
// windows runs its own loop while a window is dragged or a menu is open; this keeps timers
// and posted work going through those
constexpr UINT_PTR kModalPumpTimer = 1;
constexpr UINT kModalPumpMs = 10;

HINSTANCE appInstance()
{
    return GetModuleHandleW(nullptr);
}

void registerClass(const wchar_t *name, WNDPROC proc, HBRUSH background)
{
    WNDCLASSEXW wc{};
    if (GetClassInfoExW(appInstance(), name, &wc))
        return;
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = proc;
    wc.hInstance = appInstance();
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.hbrBackground = background;
    wc.lpszClassName = name;
    RegisterClassExW(&wc);
}

class Win32MainLoop : public MainLoop
{
  public:
    Win32MainLoop() : mainThread_(GetCurrentThreadId())
    {
        registerClass(kLoopClass, &Win32MainLoop::proc, nullptr);
        hwnd_ = CreateWindowExW(0, kLoopClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                appInstance(), this);
        if (hwnd_)
            SetTimer(hwnd_, kModalPumpTimer, kModalPumpMs, nullptr);
    }

    ~Win32MainLoop() override
    {
        if (!hwnd_)
            return;
        KillTimer(hwnd_, kModalPumpTimer);
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
    }

    TimerId addTimer(uint32_t periodMs, std::function<void()> fn) override
    {
        auto id = nextTimer_++;
        periodMs = std::max(periodMs, 1u);
        timers_[id] = {periodMs, Clock::now() + std::chrono::milliseconds(periodMs),
                       std::move(fn)};
        return id;
    }

    void removeTimer(TimerId id) override { timers_.erase(id); }

    // plugins on windows have no posix fds, and the host does not offer the extension
    bool addFd(int, uint32_t, FdCallback) override { return false; }
    bool modifyFd(int, uint32_t) override { return false; }
    bool removeFd(int) override { return false; }

    void post(std::function<void()> fn) override
    {
        {
            std::lock_guard<std::mutex> g(postedLock_);
            posted_.push_back(std::move(fn));
        }
        // one message in the queue at a time is enough to drain them all
        if (!postPending_.exchange(true) && hwnd_)
            PostMessageW(hwnd_, kPostMessage, 0, 0);
    }

    void run() override
    {
        quit_ = false;
        // so waits and timers land within a millisecond, not the default 15.6
        timeBeginPeriod(1);
        while (!quit_) {
            int wait = service();
            if (quit_)
                break;
            MsgWaitForMultipleObjectsEx(0, nullptr, wait < 0 ? INFINITE : (DWORD)wait,
                                        QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            MSG m;
            while (!quit_ && PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
                // a plugin's PostQuitMessage is not ours to act on
                if (m.message == WM_QUIT)
                    continue;
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        }
        timeEndPeriod(1);
    }

    void quit() override
    {
        quit_ = true;
        if (hwnd_)
            PostMessageW(hwnd_, WM_NULL, 0, 0);
    }

    bool isMainThread() const override { return GetCurrentThreadId() == mainThread_; }

  private:
    using Clock = std::chrono::steady_clock;
    struct Timer
    {
        uint32_t periodMs;
        Clock::time_point next;
        std::function<void()> fn;
    };

    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        if (msg == WM_NCCREATE) {
            auto *cs = reinterpret_cast<CREATESTRUCTW *>(l);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        auto *self = reinterpret_cast<Win32MainLoop *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (self && msg == kPostMessage) {
            self->postPending_ = false;
            self->runPosted();
            return 0;
        }
        if (self && msg == WM_TIMER && w == kModalPumpTimer) {
            self->service();
            return 0;
        }
        return DefWindowProcW(h, msg, w, l);
    }

    // posted work, then due timers; returns the ms until the next timer, or -1 for none
    int service()
    {
        runPosted();
        int wait = runTimers();
        std::lock_guard<std::mutex> g(postedLock_);
        return posted_.empty() ? wait : 0;
    }

    void runPosted()
    {
        std::vector<std::function<void()>> work;
        {
            std::lock_guard<std::mutex> g(postedLock_);
            work.swap(posted_);
        }
        for (auto &fn : work)
            fn();
    }

    int runTimers()
    {
        auto now = Clock::now();
        std::vector<TimerId> due;
        for (auto &[id, t] : timers_)
            if (t.next <= now)
                due.push_back(id);
        // a callback may add or remove timers, or run a nested loop which services them
        for (auto id : due) {
            auto it = timers_.find(id);
            if (it == timers_.end() || it->second.next > now)
                continue;
            auto &t = it->second;
            t.next += std::chrono::milliseconds(t.periodMs);
            // a stalled loop skips the ticks it missed rather than running them back to back
            if (t.next <= now)
                t.next = now + std::chrono::milliseconds(t.periodMs);
            auto fn = t.fn;
            fn();
        }
        if (timers_.empty())
            return -1;
        auto next = Clock::time_point::max();
        for (auto &[id, t] : timers_)
            next = std::min(next, t.next);
        auto us =
            std::chrono::duration_cast<std::chrono::microseconds>(next - Clock::now()).count();
        return (int)std::clamp<long long>((us + 999) / 1000, 0, 1000);
    }

    DWORD mainThread_;
    HWND hwnd_{nullptr};
    std::map<TimerId, Timer> timers_;
    TimerId nextTimer_{1};
    bool quit_{false};
    std::mutex postedLock_;
    std::vector<std::function<void()>> posted_;
    std::atomic<bool> postPending_{false};
};

// a top level HWND whose messages go to handle(); the subclass outlives its window
class NativeWindow
{
  public:
    virtual ~NativeWindow() { destroy(); }

    HWND hwnd() const { return hwnd_; }

  protected:
    bool create(const wchar_t *cls, DWORD style, const std::string &title)
    {
        style_ = style;
        hwnd_ = CreateWindowExW(0, cls, win32::widen(title).c_str(), style, CW_USEDEFAULT,
                                CW_USEDEFAULT, 100, 100, nullptr, nullptr, appInstance(), this);
        return hwnd_ != nullptr;
    }

    void destroy()
    {
        if (!hwnd_)
            return;
        // nothing may reach a subclass which is already gone
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }

    // true when handled, with the result to return
    virtual bool handle(UINT msg, WPARAM w, LPARAM l, LRESULT &result) = 0;

    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        if (msg == WM_NCCREATE) {
            auto *cs = reinterpret_cast<CREATESTRUCTW *>(l);
            auto *self = static_cast<NativeWindow *>(cs->lpCreateParams);
            self->hwnd_ = h;
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto *self = reinterpret_cast<NativeWindow *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        LRESULT result = 0;
        // handle may destroy self, so nothing touches it afterwards
        if (self && self->handle(msg, w, l, result))
            return result;
        return DefWindowProcW(h, msg, w, l);
    }

    UINT dpi() const { return hwnd_ ? GetDpiForWindow(hwnd_) : USER_DEFAULT_SCREEN_DPI; }

    // the outer size for a client size, in physical pixels at the window's dpi
    SIZE frameFor(int width, int height) const
    {
        RECT r{0, 0, width, height};
        AdjustWindowRectExForDpi(&r, style_, FALSE, 0, dpi());
        return {r.right - r.left, r.bottom - r.top};
    }

    void setClientSize(int width, int height)
    {
        auto s = frameFor(std::max(width, 1), std::max(height, 1));
        SetWindowPos(hwnd_, nullptr, 0, 0, s.cx, s.cy, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }

    void clientSize(int &width, int &height) const
    {
        RECT r{};
        GetClientRect(hwnd_, &r);
        width = r.right - r.left;
        height = r.bottom - r.top;
    }

    void setStyle(DWORD style)
    {
        int w = 0, h = 0;
        clientSize(w, h);
        style_ = style;
        SetWindowLongPtrW(hwnd_, GWL_STYLE, (LONG_PTR)style);
        auto s = frameFor(w, h);
        SetWindowPos(hwnd_, nullptr, 0, 0, s.cx, s.cy,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }

    void setTitle(const std::string &title) { SetWindowTextW(hwnd_, win32::widen(title).c_str()); }

    void showWindow()
    {
        ShowWindow(hwnd_, SW_SHOWNORMAL);
        SetForegroundWindow(hwnd_);
    }

    HWND hwnd_{nullptr};
    DWORD style_{0};
};

DWORD windowStyle(bool resizable)
{
    DWORD s = WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN;
    if (!resizable)
        s &= ~(DWORD)(WS_THICKFRAME | WS_MAXIMIZEBOX);
    return s;
}

// the clap parent: its client area in physical pixels, the units clap's win32 api uses
class Win32Window : public Window, NativeWindow
{
  public:
    Win32Window(const WindowSpec &spec, WindowListener *listener)
        : listener_(listener), resizable_(spec.resizable)
    {
        registerClass(kClapClass, &NativeWindow::proc,
                      static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        // no sizes reach the listener until the window has the one asked for
        settingSize_ = true;
        if (create(kClapClass, windowStyle(resizable_), spec.title))
            setClientSize((int)std::max(spec.width, 1u), (int)std::max(spec.height, 1u));
        settingSize_ = false;
    }

    ~Win32Window() override { listener_ = nullptr; }

    bool ok() const { return hwnd_ != nullptr; }

    void setTitle(const std::string &title) override { NativeWindow::setTitle(title); }

    void setContentSize(uint32_t width, uint32_t height) override
    {
        // as on the other platforms, this does not echo back to the listener
        settingSize_ = true;
        setClientSize((int)width, (int)height);
        settingSize_ = false;
    }

    void contentSize(uint32_t &width, uint32_t &height) const override
    {
        int w = 0, h = 0;
        clientSize(w, h);
        width = (uint32_t)std::max(w, 0);
        height = (uint32_t)std::max(h, 0);
    }

    void setResizable(bool resizable) override
    {
        if (resizable == resizable_)
            return;
        resizable_ = resizable;
        settingSize_ = true;
        setStyle(windowStyle(resizable_));
        settingSize_ = false;
    }

    void show() override { showWindow(); }
    void hide() override { ShowWindow(hwnd_, SW_HIDE); }

    clap_window_t clapWindow() const override
    {
        clap_window_t w{};
        w.api = CLAP_WINDOW_API_WIN32;
        w.win32 = hwnd_;
        return w;
    }

  private:
    bool handle(UINT msg, WPARAM w, LPARAM l, LRESULT &result) override
    {
        switch (msg) {
        case WM_CLOSE:
            if (listener_)
                listener_->onCloseRequested();
            return true;
        case WM_SIZING: {
            if (!listener_)
                return false;
            auto *r = reinterpret_cast<RECT *>(l);
            auto frame = frameFor(0, 0);
            uint32_t cw = (uint32_t)std::max(1L, (r->right - r->left) - frame.cx);
            uint32_t ch = (uint32_t)std::max(1L, (r->bottom - r->top) - frame.cy);
            listener_->adjustSize(cw, ch);
            LONG fw = (LONG)cw + frame.cx, fh = (LONG)ch + frame.cy;
            // keep the edge which is not being dragged where it is
            if (w == WMSZ_LEFT || w == WMSZ_TOPLEFT || w == WMSZ_BOTTOMLEFT)
                r->left = r->right - fw;
            else
                r->right = r->left + fw;
            if (w == WMSZ_TOP || w == WMSZ_TOPLEFT || w == WMSZ_TOPRIGHT)
                r->top = r->bottom - fh;
            else
                r->bottom = r->top + fh;
            result = TRUE;
            return true;
        }
        case WM_SIZE:
            if (w != SIZE_MINIMIZED && !settingSize_ && listener_)
                listener_->onResized(std::max<uint32_t>(LOWORD(l), 1),
                                     std::max<uint32_t>(HIWORD(l), 1));
            return true;
        case WM_DPICHANGED:
            // the plugin's size is in physical pixels; it keeps it on another monitor
            return true;
        default:
            return false;
        }
    }

    WindowListener *listener_;
    bool resizable_;
    bool settingSize_{false};
};

constexpr int kDoubleClickSlop = 4;

// a host-drawn window: logical units outside, the canvas at physical pixels when high
// resolution, else at logical ones and stretched
class Win32CanvasWindow : public CanvasWindow, NativeWindow
{
  public:
    Win32CanvasWindow(const WindowSpec &spec, CanvasWindowListener *listener)
        : listener_(listener), width_(std::max(spec.width, 1u)),
          height_(std::max(spec.height, 1u)), resizable_(spec.resizable),
          highResolution_(spec.highResolution)
    {
        registerClass(kCanvasClass, &NativeWindow::proc, nullptr);
        settingSize_ = true;
        if (create(kCanvasClass, windowStyle(resizable_), spec.title))
            applySize();
        settingSize_ = false;
    }

    ~Win32CanvasWindow() override { listener_ = nullptr; }

    bool ok() const { return hwnd_ != nullptr; }

    void setTitle(const std::string &title) override { NativeWindow::setTitle(title); }

    void setContentSize(uint32_t width, uint32_t height) override
    {
        width = std::max(width, 1u);
        height = std::max(height, 1u);
        bool changed = width != width_ || height != height_;
        width_ = width;
        height_ = height;
        applySize();
        // like the other platforms' canvas windows, a programmatic size is reported too
        if (changed && listener_)
            listener_->onResized(width_, height_);
    }

    void contentSize(uint32_t &width, uint32_t &height) const override
    {
        width = width_;
        height = height_;
    }

    void show() override { showWindow(); }

    void hide() override
    {
        releaseKeys();
        ShowWindow(hwnd_, SW_HIDE);
    }

    void invalidate() override
    {
        dirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

  private:
    double windowScale() const { return dpi() / (double)USER_DEFAULT_SCREEN_DPI; }
    double canvasScale() const { return highResolution_ ? windowScale() : 1.0; }

    // sizes the window for the logical size at the current dpi
    void applySize()
    {
        double s = windowScale();
        bool was = settingSize_;
        settingSize_ = true;
        setClientSize((int)std::lround(width_ * s), (int)std::lround(height_ * s));
        settingSize_ = was;
        fitCanvas();
    }

    void fitCanvas()
    {
        int pw = 0, ph = 0;
        clientSize(pw, ph);
        int cw = highResolution_ ? std::max(pw, 1) : (int)width_;
        int ch = highResolution_ ? std::max(ph, 1) : (int)height_;
        if (cw == canvas_.width() && ch == canvas_.height() && canvasScale() == paintedScale_)
            return;
        canvas_.resize(cw, ch);
        paintedScale_ = canvasScale();
        invalidate();
    }

    void paint(HDC dc)
    {
        if (dirty_ && listener_) {
            dirty_ = false;
            canvas_.resetClip();
            listener_->paint(canvas_, canvasScale());
        }
        if (canvas_.width() <= 0 || canvas_.height() <= 0)
            return;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        // the canvas's row length, which may be longer than its width
        bi.bmiHeader.biWidth = canvas_.strideBytes() / 4;
        // negative for rows top down
        bi.bmiHeader.biHeight = -canvas_.height();
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        int pw = 0, ph = 0;
        clientSize(pw, ph);
        if (highResolution_) {
            SetDIBitsToDevice(dc, 0, 0, (DWORD)canvas_.width(), (DWORD)canvas_.height(), 0, 0, 0,
                              (UINT)canvas_.height(), canvas_.data(), &bi, DIB_RGB_COLORS);
        } else {
            SetStretchBltMode(dc, COLORONCOLOR);
            StretchDIBits(dc, 0, 0, pw, ph, 0, 0, canvas_.width(), canvas_.height(),
                          canvas_.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
        }
    }

    static uint32_t mods()
    {
        uint32_t m = 0;
        if (GetKeyState(VK_SHIFT) & 0x8000)
            m |= kModShift;
        if (GetKeyState(VK_CONTROL) & 0x8000)
            m |= kModControl;
        if (GetKeyState(VK_MENU) & 0x8000)
            m |= kModAlt;
        if ((GetKeyState(VK_LWIN) | GetKeyState(VK_RWIN)) & 0x8000)
            m |= kModCommand;
        return m;
    }

    void logical(LPARAM l, int &x, int &y) const
    {
        double s = windowScale();
        x = (int)std::floor(GET_X_LPARAM(l) / s);
        y = (int)std::floor(GET_Y_LPARAM(l) / s);
    }

    void mouseDown(MouseButton button, LPARAM l)
    {
        SetFocus(hwnd_);
        SetCapture(hwnd_);
        int px = GET_X_LPARAM(l), py = GET_Y_LPARAM(l);
        LONG t = GetMessageTime();
        int slop = std::max(kDoubleClickSlop, GetSystemMetrics(SM_CXDOUBLECLK) / 2);
        bool again = clicks_ > 0 && button == lastButton_ &&
                     (DWORD)(t - lastClickTime_) < GetDoubleClickTime() &&
                     std::abs(px - lastX_) <= slop && std::abs(py - lastY_) <= slop;
        clicks_ = again ? clicks_ + 1 : 1;
        lastButton_ = button;
        lastClickTime_ = t;
        lastX_ = px;
        lastY_ = py;
        int x, y;
        logical(l, x, y);
        if (listener_)
            listener_->onMouseDown(x, y, button, mods(), clicks_);
    }

    void mouseUp(MouseButton button, WPARAM w, LPARAM l)
    {
        if (!(w & (MK_LBUTTON | MK_RBUTTON | MK_MBUTTON)))
            ReleaseCapture();
        int x, y;
        logical(l, x, y);
        if (listener_)
            listener_->onMouseUp(x, y, button, mods());
    }

    static uint32_t scancode(WPARAM w, LPARAM l)
    {
        uint32_t code = (uint32_t)(l >> 16) & 0xff;
        if (code == 0)
            // injected input may carry no scan code
            code = MapVirtualKeyW((UINT)w, MAPVK_VK_TO_VSC_EX);
        else if (l & (1 << 24))
            code |= 0xE000;
        return code;
    }

    void key(WPARAM w, LPARAM l, bool down)
    {
        auto k = keyFromWin32Scancode(scancode(w, l));
        if (k != KeyCode::Unknown) {
            if (down) {
                bool repeat = keys_.press(k) || (l & (1 << 30));
                if (listener_)
                    listener_->onKey(k, true, repeat, mods());
            } else if (keys_.release(k) && listener_) {
                listener_->onKey(k, false, false, mods());
            }
        }
        // with both shifts held windows sends one key up for the pair
        if (!down && w == VK_SHIFT) {
            for (auto [vk, sk] : {std::pair{VK_LSHIFT, KeyCode::LeftShift},
                                  std::pair{VK_RSHIFT, KeyCode::RightShift}})
                if (keys_.isDown(sk) && !(GetKeyState(vk) & 0x8000)) {
                    keys_.release(sk);
                    if (listener_)
                        listener_->onKey(sk, false, false, mods());
                }
        }
    }

    void releaseKeys()
    {
        auto *l = listener_;
        keys_.releaseAll([l](KeyCode k) {
            if (l)
                l->onKey(k, false, false, 0);
        });
    }

    bool handle(UINT msg, WPARAM w, LPARAM l, LRESULT &result) override
    {
        switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(hwnd_, &ps);
            paint(dc);
            EndPaint(hwnd_, &ps);
            return true;
        }
        case WM_ERASEBKGND:
            result = 1;
            return true;
        case WM_SIZE: {
            if (w == SIZE_MINIMIZED)
                return true;
            if (settingSize_) {
                fitCanvas();
                return true;
            }
            double s = windowScale();
            uint32_t lw = (uint32_t)std::max(1L, std::lround(LOWORD(l) / s));
            uint32_t lh = (uint32_t)std::max(1L, std::lround(HIWORD(l) / s));
            bool changed = lw != width_ || lh != height_;
            width_ = lw;
            height_ = lh;
            fitCanvas();
            if (changed && listener_)
                listener_->onResized(width_, height_);
            return true;
        }
        case WM_DPICHANGED: {
            // the logical size stays; the window and canvas follow the new scale
            auto *r = reinterpret_cast<RECT *>(l);
            settingSize_ = true;
            SetWindowPos(hwnd_, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            applySize();
            settingSize_ = false;
            invalidate();
            return true;
        }
        case WM_CLOSE:
            if (listener_)
                listener_->onCloseRequested();
            return true;
        case WM_SETFOCUS:
            if (listener_)
                listener_->onFocus(true);
            return true;
        case WM_KILLFOCUS:
            releaseKeys();
            if (listener_)
                listener_->onFocus(false);
            return true;
        case WM_LBUTTONDOWN:
            mouseDown(MouseButton::Left, l);
            return true;
        case WM_MBUTTONDOWN:
            mouseDown(MouseButton::Middle, l);
            return true;
        case WM_RBUTTONDOWN:
            mouseDown(MouseButton::Right, l);
            return true;
        case WM_LBUTTONUP:
            mouseUp(MouseButton::Left, w, l);
            return true;
        case WM_MBUTTONUP:
            mouseUp(MouseButton::Middle, w, l);
            return true;
        case WM_RBUTTONUP:
            mouseUp(MouseButton::Right, w, l);
            return true;
        case WM_MOUSEMOVE: {
            int x, y;
            logical(l, x, y);
            if (listener_)
                listener_->onMouseMove(x, y, mods());
            return true;
        }
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd_, &p);
            double s = windowScale();
            double notches = GET_WHEEL_DELTA_WPARAM(w) / (double)WHEEL_DELTA;
            if (notches != 0 && listener_)
                listener_->onWheel((int)std::floor(p.x / s), (int)std::floor(p.y / s), notches,
                                   mods());
            return true;
        }
        case WM_SYSKEYDOWN:
            // alt+f4 and alt+space keep their usual meaning
            if (w == VK_F4 || w == VK_SPACE)
                return false;
            key(w, l, true);
            return true;
        case WM_KEYDOWN:
            key(w, l, true);
            return true;
        case WM_KEYUP:
        case WM_SYSKEYUP:
            // the default would put a lone alt or f10 into menu mode, eating the next key
            key(w, l, false);
            return true;
        case WM_SYSCHAR:
            // no menu to drive, and the default beeps
            return w != VK_SPACE;
        default:
            return false;
        }
    }

    CanvasWindowListener *listener_;
    Canvas canvas_;
    uint32_t width_, height_;
    bool resizable_;
    bool highResolution_;
    bool settingSize_{false};
    bool dirty_{true};
    double paintedScale_{0};
    KeyTracker keys_;
    MouseButton lastButton_{MouseButton::Left};
    LONG lastClickTime_{0};
    int lastX_{0}, lastY_{0}, clicks_{0};
};

class Win32Platform;
std::atomic<Win32Platform *> gPlatform{nullptr};
// set once the platform is gone, which is after the plugin has been shut down
HANDLE gShutDown = CreateEventW(nullptr, TRUE, FALSE, nullptr);

class Win32Platform : public Platform
{
  public:
    Win32Platform()
    {
        ResetEvent(gShutDown);
        gPlatform = this;
        SetConsoleCtrlHandler(&Win32Platform::onConsoleCtrl, TRUE);
    }

    ~Win32Platform() override
    {
        SetConsoleCtrlHandler(&Win32Platform::onConsoleCtrl, FALSE);
        gPlatform = nullptr;
        SetEvent(gShutDown);
    }

    MainLoop &loop() override { return loop_; }
    const char *clapWindowApi() const override { return CLAP_WINDOW_API_WIN32; }
    bool usesPhysicalPixels() const override { return true; }

    // the monitor of our window in front, else the primary one
    double displayScale() const override
    {
        HWND fg = GetForegroundWindow();
        DWORD pid = 0;
        if (fg)
            GetWindowThreadProcessId(fg, &pid);
        HMONITOR m = fg && pid == GetCurrentProcessId()
                         ? MonitorFromWindow(fg, MONITOR_DEFAULTTOPRIMARY)
                         : MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
        UINT dx = 0, dy = 0;
        if (GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &dx, &dy) != S_OK || dx == 0)
            dx = GetDpiForSystem();
        return dx / (double)USER_DEFAULT_SCREEN_DPI;
    }

    std::unique_ptr<Window> createWindow(const WindowSpec &spec, WindowListener *listener) override
    {
        auto w = std::make_unique<Win32Window>(spec, listener);
        if (!w->ok())
            return nullptr;
        return w;
    }

    std::unique_ptr<CanvasWindow> createCanvasWindow(const WindowSpec &spec,
                                                     CanvasWindowListener *listener) override
    {
        auto w = std::make_unique<Win32CanvasWindow>(spec, listener);
        if (!w->ok())
            return nullptr;
        return w;
    }

    void setQuitHandler(std::function<void()> fn) override { quitHandler_ = std::move(fn); }

  private:
    // on its own thread; closing the console ends the process once this returns
    static BOOL WINAPI onConsoleCtrl(DWORD type)
    {
        if (type != CTRL_CLOSE_EVENT && type != CTRL_LOGOFF_EVENT &&
            type != CTRL_SHUTDOWN_EVENT)
            return FALSE;
        auto *p = gPlatform.load();
        if (!p)
            return FALSE;
        p->loop_.post([p] {
            if (p->quitHandler_)
                p->quitHandler_();
        });
        // windows allows five seconds; take most of them to shut the plugin down in order
        WaitForSingleObject(gShutDown, 4500);
        return TRUE;
    }

    Win32MainLoop loop_;
    std::function<void()> quitHandler_;
};

} // namespace

std::unique_ptr<Platform> makeWin32Platform()
{
    return std::make_unique<Win32Platform>();
}

} // namespace deh

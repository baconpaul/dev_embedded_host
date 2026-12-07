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

#include <windows.h>
#include <windowsx.h>

namespace sawfilter
{

namespace
{
constexpr UINT_PTR kRepaintTimer = 1;
constexpr UINT kRepaintMs = 33;
constexpr const wchar_t *kClassName = L"SawFilterGui";

// the dll's own module, which the window class belongs to
HINSTANCE moduleInstance()
{
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&moduleInstance), &m);
    return m;
}

// registered while any view is open, so an unloaded dll leaves no class behind
int gViews = 0;

class Win32View : public View
{
  public:
    explicit Win32View(Gui &gui) : gui_(gui)
    {
        if (gViews++ == 0) {
            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.style = CS_DBLCLKS;
            wc.lpfnWndProc = &Win32View::proc;
            wc.hInstance = moduleInstance();
            wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
            wc.lpszClassName = kClassName;
            RegisterClassExW(&wc);
        }
    }

    ~Win32View() override
    {
        // the host may have destroyed its window, and ours with it, already
        if (hwnd_ && IsWindow(hwnd_)) {
            KillTimer(hwnd_, kRepaintTimer);
            SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
            DestroyWindow(hwnd_);
        }
        if (--gViews == 0)
            UnregisterClassW(kClassName, moduleInstance());
    }

    bool attach(const clap_window_t *parent) override
    {
        auto &p = gui_.plugin;
        hwnd_ = CreateWindowExW(0, kClassName, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, kGuiWidth,
                                kGuiHeight, static_cast<HWND>(parent->win32), nullptr,
                                moduleInstance(), this);
        if (!hwnd_) {
            p.log(CLAP_LOG_ERROR, "saw filter: could not create the gui window");
            return false;
        }
        // on windows a plugin keeps its own time; the host's timer-support is not needed
        SetTimer(hwnd_, kRepaintTimer, kRepaintMs, nullptr);
        return true;
    }

    bool show() override
    {
        if (!hwnd_)
            return false;
        ShowWindow(hwnd_, SW_SHOW);
        return true;
    }

    bool hide() override
    {
        if (!hwnd_)
            return false;
        ShowWindow(hwnd_, SW_HIDE);
        return true;
    }

    void repaint() override
    {
        if (hwnd_)
            InvalidateRect(hwnd_, nullptr, FALSE);
    }

  private:
    static LRESULT CALLBACK proc(HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        if (msg == WM_NCCREATE) {
            auto *cs = reinterpret_cast<CREATESTRUCTW *>(l);
            SetWindowLongPtrW(h, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        auto *self = reinterpret_cast<Win32View *>(GetWindowLongPtrW(h, GWLP_USERDATA));
        if (!self)
            return DefWindowProcW(h, msg, w, l);
        return self->handle(h, msg, w, l);
    }

    void paint(HDC dc)
    {
        auto &c = gui_.canvas;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
        bi.bmiHeader.biWidth = c.strideBytes() / 4;
        // negative for rows top down; canvas words are XRGB, which is a 32 bit dib's layout
        bi.bmiHeader.biHeight = -c.height();
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        SetDIBitsToDevice(dc, 0, 0, (DWORD)c.width(), (DWORD)c.height(), 0, 0, 0,
                          (UINT)c.height(), c.data(), &bi, DIB_RGB_COLORS);
    }

    LRESULT handle(HWND h, UINT msg, WPARAM w, LPARAM l)
    {
        switch (msg) {
        case WM_DESTROY:
            // the parent is going, taking this window with it
            KillTimer(h, kRepaintTimer);
            SetWindowLongPtrW(h, GWLP_USERDATA, 0);
            hwnd_ = nullptr;
            return 0;
        case WM_TIMER:
            if (w == kRepaintTimer)
                gui_.tick();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(h, &ps);
            paint(dc);
            EndPaint(h, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            // focus, so the wheel comes here
            SetFocus(h);
            SetCapture(h);
            gui_.mouseDown(GET_X_LPARAM(l), GET_Y_LPARAM(l), msg == WM_LBUTTONDBLCLK);
            return 0;
        case WM_MOUSEMOVE:
            if (GetCapture() == h)
                gui_.mouseDrag(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            return 0;
        case WM_LBUTTONUP:
            if (GetCapture() == h)
                ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED:
            // the release above, or capture taken away mid drag
            gui_.mouseUp();
            return 0;
        case WM_MOUSEWHEEL: {
            POINT p{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(h, &p);
            gui_.wheel(p.x, p.y, GET_WHEEL_DELTA_WPARAM(w) / (double)WHEEL_DELTA);
            return 0;
        }
        default:
            return DefWindowProcW(h, msg, w, l);
        }
    }

    Gui &gui_;
    HWND hwnd_{nullptr};
};
} // namespace

const char *viewApi()
{
    return CLAP_WINDOW_API_WIN32;
}

std::unique_ptr<View> makeView(Gui &gui)
{
    return std::make_unique<Win32View>(gui);
}

} // namespace sawfilter

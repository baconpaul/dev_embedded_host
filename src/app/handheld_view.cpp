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

#include "handheld_view.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace deh
{

namespace
{
enum StickBit : uint8_t
{
    kUp = 1,
    kDown = 2,
    kLeft = 4,
    kRight = 8
};
} // namespace

HandheldView::HandheldView(Platform &platform, PluginInstance &instance,
                           std::function<void()> onClosed, std::function<void()> onQuit)
    : CanvasView(platform, instance, std::move(onClosed), "Handheld"), onQuit_(std::move(onQuit))
{}

HandheldView::~HandheldView()
{
    close();
}

bool HandheldView::open(std::string &err)
{
    if (window_)
        return true;
    if (!instance_.plugin()) {
        err = "no plugin";
        return false;
    }
    layout_ = handheldLayout(host().device());
    holds_.assign(host().device().elements.size(), 0);
    sticks_.assign(host().device().elements.size(), {});
    painted_.emplace(host().device());
    if (!openWindow((uint32_t)layout_.width, (uint32_t)layout_.height, err))
        return false;
    host().addListener(this);
    listening_ = true;
    host().setShown(true);
    visible_ = true;
    window_->show();
    window_->invalidate();
    updateShake();
    return true;
}

void HandheldView::hide()
{
    visible_ = false;
    releaseAll(Hold(kByKey | kByMouse));
    if (host().menuIsOpen())
        host().menuOpen(false);
    host().setShown(false);
    if (shakeTimer_) {
        platform_.loop().removeTimer(shakeTimer_);
        shakeTimer_ = 0;
    }
    shakeX_ = shakeY_ = 0;
    CanvasView::hide();
}

void HandheldView::close()
{
    if (!window_)
        return;
    hide();
    if (listening_) {
        host().removeListener(this);
        listening_ = false;
    }
    closeWindow();
}

HandheldModel HandheldView::model() const
{
    HandheldModel m(host().device());
    fill(m);
    return m;
}

void HandheldView::fill(HandheldModel &m) const
{
    auto &h = host();
    auto *desc = instance_.descriptor();
    m.pluginName = desc && desc->name ? desc->name : "";
    auto &els = m.device->elements;
    for (size_t i = 0; i < els.size(); ++i) {
        auto &e = els[i];
        if (embedded::isInputKind(e.kind)) {
            auto *s = h.inputState(e.id);
            m.pressed[i] = s && s->pressed ? 1 : 0;
            if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_STICK)
                m.axes[i] = s ? std::array<double, 2>{s->axes[0], s->axes[1]}
                              : std::array<double, 2>{0.0, 0.0};
        }
        if (embedded::hasPixels(e.kind))
            h.shownPixels(e.id, m.pixels[i]);
    }
    m.suspended = h.suspended();
    m.menuOpen = h.menuIsOpen();
    m.menuSelected = menuSelected_;
    m.shakeX = shakeX_;
    m.shakeY = shakeY_;
    m.screen = HandheldScreen::Idle;
    m.frame = nullptr;
    m.frameWidth = m.frameHeight = 0;
    m.textLines.clear();

    if (m.suspended) {
        m.screen = HandheldScreen::Suspended;
    } else if (!h.optedIn()) {
        m.screen = HandheldScreen::NoExtension;
    } else if (layout_.screenIndex >= 0) {
        auto id = els[(size_t)layout_.screenIndex].id;
        embedded::EmbeddedHost::DisplayView v;
        if (h.display(id, v) && v.claimed) {
            m.screen = HandheldScreen::Frame;
            m.frame = v.pixels;
            m.frameWidth = v.width;
            m.frameHeight = v.height;
        } else if (h.pluginOwns(id)) {
            m.screen = HandheldScreen::Text;
            m.textLines = h.textLines(id);
        }
    }
}

void HandheldView::paint(Canvas &canvas, double scale)
{
    if (!painted_)
        painted_.emplace(host().device());
    auto &m = *painted_;
    fill(m);
    canvas.resetClip();
    if (canvasChanged(canvas, scale)) {
        case_.resize(canvas.width(), canvas.height());
        Painter cp(case_, scale);
        // the case is drawn still; the blit below shakes it
        int sx = m.shakeX, sy = m.shakeY;
        m.shakeX = m.shakeY = 0;
        renderHandheldCase(cp, m, layout_);
        m.shakeX = sx;
        m.shakeY = sy;
    }
    int dx = (int)std::lround(m.shakeX * scale), dy = (int)std::lround(m.shakeY * scale);
    if (dx || dy)
        canvas.fill(kHandheldBackground);
    canvas.blit(case_, dx, dy);
    Painter p(canvas, scale);
    renderHandheldParts(p, m, layout_);
}

void HandheldView::hold(clap_id element, Hold by, bool down)
{
    int i = host().device().elementIndex(element);
    if (i < 0 || (size_t)i >= holds_.size())
        return;
    auto &h = holds_[(size_t)i];
    bool was = h != 0;
    h = down ? (uint8_t)(h | by) : (uint8_t)(h & ~by);
    if (was != (h != 0)) {
        host().press(element, h != 0);
        invalidateWindow();
    }
}

void HandheldView::releaseAll(Hold by)
{
    auto &els = host().device().elements;
    for (size_t i = 0; i < holds_.size() && i < els.size(); ++i)
        if (holds_[i] & by)
            hold(els[i].id, by, false);
    mouseButton_ = mousePush_ = CLAP_INVALID_ID;
    for (size_t i = 0; i < sticks_.size(); ++i) {
        auto &s = sticks_[i];
        bool changed = false;
        if ((by & kByKey) && s.keys) {
            s.keys = 0;
            changed = true;
        }
        if ((by & kByMouse) && s.mouse) {
            s.mouse = false;
            changed = true;
        }
        if (changed)
            updateStick((int)i);
    }
    if (by & kByMouse)
        dragStick_ = -1;
}

clap_id HandheldView::pushSwitchOf(clap_id parent) const
{
    for (auto &p : host().device().elements)
        if (p.parent_id == parent && p.kind == CLAP_EMBEDDED_HARDWARE_KIND_BUTTON)
            return p.id;
    return CLAP_INVALID_ID;
}

void HandheldView::updateStick(int index)
{
    auto &els = host().device().elements;
    if (index < 0 || (size_t)index >= sticks_.size() || (size_t)index >= els.size())
        return;
    auto &s = sticks_[(size_t)index];
    double x = 0, y = 0;
    if (s.mouse) {
        x = s.x;
        y = s.y;
    } else {
        x = ((s.keys & kRight) ? 1 : 0) - ((s.keys & kLeft) ? 1 : 0);
        y = ((s.keys & kUp) ? 1 : 0) - ((s.keys & kDown) ? 1 : 0);
        // a stick in a round gate reaches the diagonal at 0.707 each way
        if (x != 0 && y != 0) {
            x *= std::sqrt(0.5);
            y *= std::sqrt(0.5);
        }
    }
    host().setAxes(els[(size_t)index].id, x, y);
    invalidateWindow();
}

void HandheldView::stickKey(const HandheldKey &k, bool down)
{
    int i = host().device().elementIndex(k.element);
    if (i < 0 || (size_t)i >= sticks_.size())
        return;
    uint8_t bit = k.dy > 0 ? kUp : k.dy < 0 ? kDown : k.dx < 0 ? kLeft : kRight;
    auto &s = sticks_[(size_t)i];
    uint8_t was = s.keys;
    s.keys = down ? (uint8_t)(s.keys | bit) : (uint8_t)(s.keys & ~bit);
    if (s.keys != was)
        updateStick(i);
}

void HandheldView::stickMouse(int index, int x, int y)
{
    if (index < 0 || (size_t)index >= sticks_.size())
        return;
    RectF r = layout_.elements[(size_t)index];
    // the cap follows the pointer to the well's edge
    double reach = std::max(1.0, std::min(r.w, r.h) / 2);
    double ax = (x + 0.5 - r.cx()) / reach, ay = (r.cy() - (y + 0.5)) / reach;
    double len = std::hypot(ax, ay);
    if (len > 1) {
        ax /= len;
        ay /= len;
    }
    auto &s = sticks_[(size_t)index];
    s.mouse = true;
    s.x = ax;
    s.y = ay;
    updateStick(index);
}

void HandheldView::moveMenu(int steps)
{
    menuSelected_ =
        ((menuSelected_ + steps) % kHandheldMenuItems + kHandheldMenuItems) % kHandheldMenuItems;
    invalidateWindow();
}

void HandheldView::toggleSuspend()
{
    if (host().suspended()) {
        instance_.resumeDevice();
        std::printf("handheld: device woken\n");
    } else {
        instance_.suspendDevice();
        std::printf("handheld: device suspended\n");
    }
    std::fflush(stdout);
    invalidateWindow();
}

void HandheldView::setMenu(bool open)
{
    if (open == host().menuIsOpen())
        return;
    if (open)
        menuSelected_ = 0;
    host().menuOpen(open);
    std::printf("handheld: menu %s\n", open ? "open" : "closed");
    std::fflush(stdout);
    invalidateWindow();
}

void HandheldView::activateMenu(int index)
{
    setMenu(false);
    switch (index) {
    case 1:
        toggleSuspend();
        break;
    case 2:
        std::printf("handheld: quit from the menu\n");
        std::fflush(stdout);
        if (onQuit_)
            onQuit_();
        break;
    default:
        break;
    }
}

void HandheldView::menuKey(const HandheldKey &k)
{
    auto &d = host().device();
    auto *e = d.element(k.element);
    if (!e)
        return;
    switch (e->role) {
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_UP:
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_LEFT:
        moveMenu(-1);
        break;
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_DOWN:
    case CLAP_EMBEDDED_HARDWARE_INPUT_DPAD_RIGHT:
        moveMenu(1);
        break;
    case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_SOUTH:
    case CLAP_EMBEDDED_HARDWARE_INPUT_FACE_EAST:
    case CLAP_EMBEDDED_HARDWARE_INPUT_START:
        activateMenu(menuSelected_);
        break;
    default:
        break;
    }
}

void HandheldView::onKey(KeyCode key, bool down, bool repeat, uint32_t mods)
{
    auto k = handheldKeyBinding(key);
    switch (k.action) {
    case HandheldKey::ToggleSuspend:
        if (down && !repeat)
            toggleSuspend();
        return;
    case HandheldKey::Stick:
        if (!repeat)
            stickKey(k, down);
        return;
    case HandheldKey::Button:
        break;
    default:
        return;
    }
    if (!down) {
        hold(k.element, kByKey, false);
        return;
    }
    if (repeat)
        return;
    auto &d = host().device();
    auto *e = d.element(k.element);
    if (!e)
        return;
    if (e->role == CLAP_EMBEDDED_HARDWARE_INPUT_MENU) {
        // pressed first, so a plugin which watches MENU sees it before the host takes over
        hold(k.element, kByKey, true);
        setMenu(!host().menuIsOpen());
        return;
    }
    auto *menu = d.byRole(CLAP_EMBEDDED_HARDWARE_INPUT_MENU);
    if (host().menuIsOpen() && menu && e->panel_id == menu->panel_id) {
        menuKey(k);
        return;
    }
    hold(k.element, kByKey, true);
}

void HandheldView::onMouseDown(int x, int y, MouseButton button, uint32_t mods, int clicks)
{
    if (host().menuIsOpen() && button == MouseButton::Left) {
        for (int i = 0; i < kHandheldMenuItems; ++i)
            if (layout_.menuItem(i).contains(x, y)) {
                activateMenu(i);
                return;
            }
    }
    auto &d = host().device();
    int i = layout_.elementAt(d, x, y);
    if (i < 0)
        return;
    auto &e = d.elements[(size_t)i];
    if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_STICK) {
        if (button == MouseButton::Left) {
            dragStick_ = i;
            stickMouse(i, x, y);
        } else if (button == MouseButton::Right) {
            auto push = pushSwitchOf(e.id);
            if (push != CLAP_INVALID_ID) {
                mousePush_ = push;
                hold(push, kByMouse, true);
            }
        }
        return;
    }
    if (button != MouseButton::Left || e.kind != CLAP_EMBEDDED_HARDWARE_KIND_BUTTON)
        return;
    mouseButton_ = e.id;
    if (e.role == CLAP_EMBEDDED_HARDWARE_INPUT_MENU) {
        hold(e.id, kByMouse, true);
        setMenu(!host().menuIsOpen());
        return;
    }
    auto *menu = d.byRole(CLAP_EMBEDDED_HARDWARE_INPUT_MENU);
    if (host().menuIsOpen() && menu && e.panel_id == menu->panel_id) {
        menuKey({HandheldKey::Button, e.id});
        return;
    }
    hold(e.id, kByMouse, true);
}

void HandheldView::onMouseUp(int x, int y, MouseButton button, uint32_t mods)
{
    if (button == MouseButton::Left) {
        if (mouseButton_ != CLAP_INVALID_ID)
            hold(mouseButton_, kByMouse, false);
        mouseButton_ = CLAP_INVALID_ID;
        if (dragStick_ >= 0) {
            // springs back to the middle, or to wherever keys still hold it
            sticks_[(size_t)dragStick_].mouse = false;
            updateStick(dragStick_);
            dragStick_ = -1;
        }
    } else if (button == MouseButton::Right) {
        if (mousePush_ != CLAP_INVALID_ID)
            hold(mousePush_, kByMouse, false);
        mousePush_ = CLAP_INVALID_ID;
    }
}

void HandheldView::onMouseMove(int x, int y, uint32_t mods)
{
    if (dragStick_ >= 0)
        stickMouse(dragStick_, x, y);
}

void HandheldView::onFocus(bool focused)
{
    // a key or button let go in another app never sends its release here
    if (!focused)
        releaseAll(Hold(kByKey | kByMouse));
}

void HandheldView::outputsChanged()
{
    updateShake();
    invalidateWindow();
}

void HandheldView::displayPresented(clap_id display)
{
    invalidateWindow();
}

void HandheldView::focusChanged(clap_id panel, bool focused)
{
    invalidateWindow();
}

void HandheldView::updateShake()
{
    double intensity = 0;
    for (auto &e : host().device().elements)
        if (e.kind == CLAP_EMBEDDED_HARDWARE_KIND_RUMBLE)
            intensity = std::max(intensity, host().rumbleIntensity(e.id));
    if (intensity > 0 && visible_) {
        if (!shakeTimer_)
            shakeTimer_ = platform_.loop().addTimer(30, [this] { updateShake(); });
        // a few pixels each way, more for a harder motor
        int amp = std::max(1, (int)std::lround(intensity * 4));
        ++shakePhase_;
        shakeX_ = (shakePhase_ & 1) ? amp : -amp;
        shakeY_ = (shakePhase_ % 3 == 0) ? -amp / 2 : amp / 2;
        invalidateWindow();
        return;
    }
    if (shakeTimer_) {
        platform_.loop().removeTimer(shakeTimer_);
        shakeTimer_ = 0;
    }
    if (shakeX_ || shakeY_) {
        shakeX_ = shakeY_ = 0;
        invalidateWindow();
    }
}

} // namespace deh

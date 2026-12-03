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

#include <cstring>

namespace sawfilter
{

namespace
{
// pixels of vertical drag for the whole range
constexpr double kDragRange = 200.0;
constexpr double kWheelStep = 0.02;

SawFilter *self(const clap_plugin_t *p)
{
    return SawFilter::from(p);
}

Gui *guiOf(const clap_plugin_t *p)
{
    return self(p)->gui();
}

bool preferredApi(const char **api, bool *floating)
{
    if (!viewApi() || !api || !floating)
        return false;
    *api = viewApi();
    *floating = false;
    return true;
}

bool fixedSize(uint32_t *w, uint32_t *h)
{
    if (!w || !h)
        return false;
    *w = kGuiWidth;
    *h = kGuiHeight;
    return true;
}

bool apiSupported(const char *api, bool floating)
{
    return !floating && api && viewApi() && !std::strcmp(api, viewApi());
}

bool sameState(const GuiState &a, const GuiState &b)
{
    return a.values == b.values && a.active == b.active && a.level == b.level;
}
} // namespace

Gui::Gui(SawFilter &p) : plugin(p) {}

Gui::~Gui()
{
    if (drag_ >= 0)
        plugin.endEdit(drag_);
    view.reset();
}

void Gui::tick()
{
    plugin.drainToMain();
    GuiState s;
    s.values = plugin.values();
    s.active = drag_;
    s.level = plugin.level();
    if (!dirty_ && sameState(s, painted_))
        return;
    dirty_ = false;
    painted_ = s;
    renderGui(canvas, s);
    if (view)
        view->repaint();
}

int Gui::knobAt(int x, int y) const
{
    for (int i = 0; i < kNumParams; ++i)
        if (guiKnobRect(i).contains(x, y))
            return i;
    return -1;
}

void Gui::mouseDown(int x, int y, bool doubleClick)
{
    int k = knobAt(x, y);
    if (k < 0)
        return;
    if (doubleClick) {
        plugin.editOnce(k, kParams[(size_t)k].def);
        tick();
        return;
    }
    drag_ = k;
    dragStartY_ = y;
    dragStartNorm_ = toNormalised(k, plugin.values()[(size_t)k]);
    plugin.beginEdit(k);
    markDirty();
    tick();
}

void Gui::mouseDrag(int x, int y)
{
    if (drag_ < 0)
        return;
    double n = dragStartNorm_ + (dragStartY_ - y) / kDragRange;
    plugin.edit(drag_, fromNormalised(drag_, n));
    tick();
}

void Gui::mouseUp()
{
    if (drag_ < 0)
        return;
    plugin.endEdit(drag_);
    drag_ = -1;
    markDirty();
    tick();
}

void Gui::wheel(int x, int y, double notches)
{
    int k = knobAt(x, y);
    if (k < 0 || drag_ >= 0 || notches == 0)
        return;
    double n = toNormalised(k, plugin.values()[(size_t)k]) + notches * kWheelStep;
    plugin.editOnce(k, fromNormalised(k, n));
    tick();
}

bool Gui::attach(const clap_window_t *window)
{
    if (!window || view)
        return false;
    auto v = makeView(*this);
    if (!v || !v->attach(window))
        return false;
    view = std::move(v);
    markDirty();
    tick();
    return true;
}

const clap_plugin_gui_t kGuiExtension = {
    [](const clap_plugin_t *, const char *api, bool floating) {
        return apiSupported(api, floating);
    },
    [](const clap_plugin_t *, const char **api, bool *floating) {
        return preferredApi(api, floating);
    },
    [](const clap_plugin_t *p, const char *api, bool floating) {
        return apiSupported(api, floating) && self(p)->createGui();
    },
    [](const clap_plugin_t *p) { self(p)->destroyGui(); },
    [](const clap_plugin_t *, double) { return false; },
    [](const clap_plugin_t *, uint32_t *w, uint32_t *h) { return fixedSize(w, h); },
    [](const clap_plugin_t *) { return false; },
    [](const clap_plugin_t *, clap_gui_resize_hints_t *) { return false; },
    [](const clap_plugin_t *, uint32_t *, uint32_t *) { return false; },
    [](const clap_plugin_t *, uint32_t w, uint32_t h) {
        return w == (uint32_t)kGuiWidth && h == (uint32_t)kGuiHeight;
    },
    [](const clap_plugin_t *p, const clap_window_t *w) { return guiOf(p) && guiOf(p)->attach(w); },
    [](const clap_plugin_t *, const clap_window_t *) { return false; },
    [](const clap_plugin_t *, const char *) {},
    [](const clap_plugin_t *p) { return guiOf(p) && guiOf(p)->show(); },
    [](const clap_plugin_t *p) { return guiOf(p) && guiOf(p)->hide(); },
};

const clap_plugin_timer_support_t kTimerExtension = {
    [](const clap_plugin_t *p, clap_id id) {
        if (auto *g = guiOf(p))
            g->onTimer(id);
    },
};

const clap_plugin_posix_fd_support_t kFdExtension = {
    [](const clap_plugin_t *p, int fd, clap_posix_fd_flags_t flags) {
        if (auto *g = guiOf(p))
            g->onFd(fd, flags);
    },
};

} // namespace sawfilter

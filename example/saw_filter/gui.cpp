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
    return static_cast<SawFilter *>(p->plugin_data);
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
    s.values = plugin.mainValues;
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
    dragStartNorm_ = toNormalised(k, plugin.mainValues[(size_t)k]);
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
    double n = toNormalised(k, plugin.mainValues[(size_t)k]) + notches * kWheelStep;
    plugin.editOnce(k, fromNormalised(k, n));
    tick();
}

const clap_plugin_gui_t kGuiExtension = {
    [](const clap_plugin_t *, const char *api, bool floating) {
        return apiSupported(api, floating);
    },
    [](const clap_plugin_t *, const char **api, bool *floating) {
        if (!viewApi() || !api || !floating)
            return false;
        *api = viewApi();
        *floating = false;
        return true;
    },
    [](const clap_plugin_t *p, const char *api, bool floating) {
        auto *s = self(p);
        if (!apiSupported(api, floating) || s->gui)
            return false;
        s->gui = std::make_unique<Gui>(*s);
        return true;
    },
    [](const clap_plugin_t *p) { self(p)->gui.reset(); },
    [](const clap_plugin_t *, double) { return false; },
    [](const clap_plugin_t *, uint32_t *w, uint32_t *h) {
        if (!w || !h)
            return false;
        *w = kGuiWidth;
        *h = kGuiHeight;
        return true;
    },
    [](const clap_plugin_t *) { return false; },
    [](const clap_plugin_t *, clap_gui_resize_hints_t *) { return false; },
    [](const clap_plugin_t *, uint32_t *, uint32_t *) { return false; },
    [](const clap_plugin_t *, uint32_t w, uint32_t h) {
        return w == (uint32_t)kGuiWidth && h == (uint32_t)kGuiHeight;
    },
    [](const clap_plugin_t *p, const clap_window_t *window) {
        auto *s = self(p);
        if (!s->gui || !window || s->gui->view)
            return false;
        auto view = makeView(*s->gui);
        if (!view || !view->attach(window))
            return false;
        s->gui->view = std::move(view);
        s->gui->markDirty();
        s->gui->tick();
        return true;
    },
    [](const clap_plugin_t *, const clap_window_t *) { return false; },
    [](const clap_plugin_t *, const char *) {},
    [](const clap_plugin_t *p) {
        auto *s = self(p);
        return s->gui && s->gui->view && s->gui->view->show();
    },
    [](const clap_plugin_t *p) {
        auto *s = self(p);
        return s->gui && s->gui->view && s->gui->view->hide();
    },
};

const clap_plugin_timer_support_t kTimerExtension = {
    [](const clap_plugin_t *p, clap_id id) {
        auto *s = self(p);
        if (s->gui && s->gui->view)
            s->gui->view->onTimer(id);
    },
};

const clap_plugin_posix_fd_support_t kFdExtension = {
    [](const clap_plugin_t *p, int fd, clap_posix_fd_flags_t flags) {
        auto *s = self(p);
        if (s->gui && s->gui->view)
            s->gui->view->onFd(fd, flags);
    },
};

} // namespace sawfilter

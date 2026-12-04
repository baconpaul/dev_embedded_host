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

#include "remote_controls_view.h"

#include "palette.h"
#include "text.h"

#include "canvas/painter.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace deh
{

namespace
{
using namespace palette;

constexpr Color kPanelSelected = rgb(36, 40, 51);
constexpr Color kPanelSelectedTop = rgb(44, 49, 62);
constexpr Color kPanelEmpty = rgb(19, 21, 26);
constexpr Color kTrack = rgb(48, 52, 62);
constexpr Color kTrackEmpty = rgb(30, 33, 40);
constexpr Color kKnobLight = rgb(74, 79, 94);
constexpr Color kKnobDark = rgb(40, 43, 52);
constexpr Color kKnobEdge = rgb(86, 92, 108);
constexpr Color kShadow = rgb(0, 0, 0);
constexpr Color kTextEmpty = rgb(64, 68, 78);

constexpr double kTitleSize = 15;
constexpr double kLabelSize = 14;
constexpr double kNameSize = 12;
constexpr double kSmallSize = 11;
constexpr double kHintSize = 10.5;

constexpr double kPi = 3.14159265358979323846;
constexpr double kKnobStart = 225;
constexpr double kKnobSweep = 270;

// pixels of drag for a whole continuous range, and the least per step of a stepped one
constexpr double kDragPixels = 200;
constexpr double kStepPixels = 12;
constexpr double kFineFactor = 10;
constexpr double kWheelSteps = 100;
// past this the ticks run together
constexpr int kMaxDetents = 25;

Color slotColour(int i)
{
    static constexpr Color colours[kRemoteSlots] = {
        rgb(244, 96, 92),  rgb(255, 162, 64), rgb(236, 210, 72),  rgb(112, 208, 104),
        rgb(72, 200, 196), rgb(92, 152, 255), rgb(172, 124, 255), rgb(238, 112, 196)};
    return colours[(size_t)(i & 7)];
}

void drawKnob(Painter &p, double cx, double cy, double n, int detents, Color lit, Color pointer,
              Color edge, bool readOnly, bool active)
{
    if (detents > 1) {
        int at = (int)std::lround(n * (detents - 1));
        for (int i = 0; i < detents; ++i) {
            double a = (kKnobStart + kKnobSweep * i / (detents - 1)) * kPi / 180;
            p.line(cx + 35 * std::sin(a), cy - 35 * std::cos(a), cx + 38 * std::sin(a),
                   cy - 38 * std::cos(a), i == at ? lit : kKnobEdge, 1.5);
        }
    }
    p.arc(cx, cy, 30, 4, kKnobStart, kKnobSweep, kTrack);
    if (n > 0)
        p.arc(cx, cy, 30, 4, kKnobStart, kKnobSweep * n, lit);
    p.softCircle(cx, cy + 2, 20, 4, kShadow, 0.4);
    if (readOnly)
        p.fillCircle(cx, cy, 20, kKnobDark);
    else
        p.fillCircleShaded(cx, cy, 20, kKnobLight, kKnobDark);
    p.strokeCircle(cx, cy, 20, edge, active ? 1.5 : 1);
    double a = (kKnobStart + kKnobSweep * n) * kPi / 180;
    p.line(cx + 6 * std::sin(a), cy - 6 * std::cos(a), cx + 15 * std::sin(a), cy - 15 * std::cos(a),
           pointer, 2.5);
}

void drawSwitch(Painter &p, double cx, double cy, bool on, Color lit, Color edge, bool readOnly,
                bool active)
{
    RectF track{cx - 32, cy - 16, 64, 32};
    p.fillRoundRect(track, 16, on ? lit : kTrack);
    p.strokeRoundRect(track, 16, edge, active ? 1.5 : 1);
    double tx = on ? track.right() - 16 : track.x + 16;
    p.softCircle(tx, cy + 2, 12, 3, kShadow, 0.4);
    if (readOnly)
        p.fillCircle(tx, cy, 12, kKnobDark);
    else
        p.fillCircleShaded(tx, cy, 12, kKnobLight, kKnobDark);
    p.strokeCircle(tx, cy, 12, kKnobEdge, 1);
}

void drawSlot(Painter &p, const Rect &r, int index, const RemoteSlotModel &s, bool selected,
              bool active)
{
    auto box = RectF(r).inset(4);
    auto colour = slotColour(index);
    auto number = std::to_string(index + 1);
    double cx = box.cx(), cy = box.y + 50;
    RectF numberBox{box.x + 9, box.y + 7, 24, 14};
    RectF nameBox{box.x + 6, box.y + 88, box.w - 12, 14};
    RectF valueBox{box.x + 6, box.y + 106, box.w - 12, 14};

    if (!s.present) {
        p.fillRoundRect(box, 8, kPanelEmpty);
        p.text(numberBox, number, kTextEmpty, kSmallSize, Align::Start);
        p.arc(cx, cy, 30, 4, kKnobStart, kKnobSweep, kTrackEmpty);
        p.text(nameBox, "empty", kTextEmpty, kNameSize);
        return;
    }

    if (selected)
        p.fillRoundRectGradient(box, 8, kPanelSelectedTop, kPanelSelected);
    else
        p.fillRoundRectGradient(box, 8, kPanelTop, kPanel);
    if (selected)
        p.strokeRoundRect(box, 8, colour, 1.5);
    p.text(numberBox, number, selected ? colour : kDim, kSmallSize, Align::Start);

    double n = std::clamp(s.normalised, 0.0, 1.0);
    auto lit = s.readOnly ? mix(colour, kTrack, 160) : colour;
    auto textColour = s.readOnly ? kDim : kText;
    auto edge = active ? colour : kKnobEdge;
    if (s.kind == RemoteControlKind::Switch)
        drawSwitch(p, cx, cy, n >= 0.5, lit, edge, s.readOnly, active);
    else
        drawKnob(p, cx, cy, n, s.detents, lit, textColour, edge, s.readOnly, active);

    p.text(nameBox, p.fitted(s.name, nameBox.w, kNameSize), textColour, kNameSize);
    p.text(valueBox, p.fitted(s.value, valueBox.w, kNameSize), active ? colour : kDim, kNameSize);
}

void drawArrow(Painter &p, const Rect &r, bool left, bool enabled)
{
    RectF b = r;
    p.fillRoundRect(b, 6, kButton);
    auto colour = enabled ? kText : kTextEmpty;
    double cx = b.cx(), cy = b.cy(), d = left ? -1 : 1;
    p.line(cx - 3 * d, cy - 6, cx + 3 * d, cy, colour, 2);
    p.line(cx + 3 * d, cy, cx - 3 * d, cy + 6, colour, 2);
}
} // namespace

namespace remote_layout
{
Rect prevButton()
{
    return {16, 46, 28, 28};
}

Rect nextButton()
{
    return {kWidth - 44, 46, 28, 28};
}

Rect pageLabel()
{
    return {52, 46, kWidth - 104, 28};
}

Rect tab(int index, int count)
{
    if (count <= 0 || count > kMaxTabs || index < 0 || index >= count)
        return {};
    int span = kWidth - 32;
    int w = span / count;
    return {16 + index * w, 82, w - 4, 18};
}

Rect slot(int index)
{
    int col = index % 4, row = index / 4;
    return {16 + col * 152, 108 + row * 136, 152, 136};
}
} // namespace remote_layout

std::string remotePageLabel(const RemoteViewModel &m)
{
    std::string s = m.section.empty() ? m.pageName : m.section + " / " + m.pageName;
    if (m.pageCount > 0)
        s += " (" + std::to_string(m.page + 1) + " of " + std::to_string(m.pageCount) + ")";
    return s;
}

void renderRemoteControls(Canvas &c, const RemoteViewModel &m, double scale)
{
    using namespace remote_layout;
    c.resetClip();
    Painter p(c, scale);
    p.fill(kBackground);
    p.text(RectF{16, 10, 280, 20}, "Remote Controls", kText, kTitleSize, Align::Start);
    p.text(RectF{300, 10, kWidth - 316, 20}, p.fitted(m.pluginName, kWidth - 316, kNameSize), kDim,
           kNameSize, Align::End);
    p.fillRect(RectF{16, 36, kWidth - 32, 1}, kTrack);

    bool paging = m.pageCount > 1;
    drawArrow(p, prevButton(), true, paging);
    drawArrow(p, nextButton(), false, paging);
    RectF lr = pageLabel();
    p.text(lr, p.fitted(remotePageLabel(m), lr.w, kLabelSize), m.pageCount > 0 ? kText : kDim,
           kLabelSize);

    if (!m.notice.empty() && m.hasSlots) {
        RectF nr{16, 82, kWidth - 32, 18};
        p.text(nr, p.fitted(m.notice, nr.w, kNameSize), kDim, kNameSize);
    } else if (!m.pageTabs.empty()) {
        int count = (int)m.pageTabs.size();
        for (int i = 0; i < count; ++i) {
            RectF r = tab(i, count);
            if (r.empty())
                continue;
            bool current = i == m.page;
            p.fillRoundRect(r, 5, current ? kPanelSelected : kPanel);
            if (current)
                p.fillRoundRect(RectF{r.x + 8, r.bottom() - 2, r.w - 16, 2}, 1, kText);
            p.text(r, p.fitted(m.pageTabs[(size_t)i], r.w - 10, kSmallSize), current ? kText : kDim,
                   kSmallSize);
        }
    }

    if (m.hasSlots) {
        for (int i = 0; i < kRemoteSlots; ++i)
            drawSlot(p, slot(i), i, m.slots[(size_t)i], i == m.selected, i == m.active);
    } else {
        RectF body{16, 108, kWidth - 32, 272};
        p.fillRoundRect(body, 8, kPanelEmpty);
        p.text(body, p.fitted(m.notice, body.w - 24, kLabelSize), kDim, kLabelSize);
    }

    RectF hint{16, kHeight - 20, kWidth - 32, 14};
    p.text(hint,
           p.fitted("drag or wheel: edit   shift: fine   double-click: reset   "
                    "left, right, tab: page   1-8, up, down: pick and step",
                    hint.w, kHintSize),
           kTextEmpty, kHintSize);
}

void renderRemoteSlot(Canvas &c, const RemoteViewModel &m, int index, double scale)
{
    if (index < 0 || index >= kRemoteSlots || !m.hasSlots)
        return;
    c.resetClip();
    Painter p(c, scale);
    auto r = remote_layout::slot(index);
    PainterClip clip(p, r);
    p.fillRect(r, kBackground);
    drawSlot(p, r, index, m.slots[(size_t)index], index == m.selected, index == m.active);
}

std::array<bool, kRemoteSlots> remoteSlotsToPaint(const RemoteViewModel &a,
                                                  const RemoteViewModel &b, bool &whole)
{
    std::array<bool, kRemoteSlots> out{};
    whole = a.pluginName != b.pluginName || a.section != b.section || a.pageName != b.pageName ||
            a.page != b.page || a.pageCount != b.pageCount || a.pageTabs != b.pageTabs ||
            a.notice != b.notice || a.hasSlots != b.hasSlots;
    for (int i = 0; i < kRemoteSlots; ++i) {
        auto &x = a.slots[(size_t)i];
        auto &y = b.slots[(size_t)i];
        out[(size_t)i] = whole || x.present != y.present || x.readOnly != y.readOnly ||
                         x.name != y.name || x.value != y.value || x.normalised != y.normalised ||
                         x.kind != y.kind || x.detents != y.detents ||
                         (a.selected == i) != (b.selected == i) ||
                         (a.active == i) != (b.active == i);
    }
    return out;
}

RemoteControlKind remoteKind(const ParamRange &r)
{
    return r.stepped && std::round(r.max - r.min) == 1 ? RemoteControlKind::Switch
                                                       : RemoteControlKind::Knob;
}

int remoteDetents(const ParamRange &r)
{
    if (!r.stepped || r.max <= r.min)
        return 0;
    int n = (int)std::round(r.max - r.min) + 1;
    return n <= kMaxDetents ? n : 0;
}

double remoteNormalised(const ParamRange &r, double value)
{
    if (r.max <= r.min)
        return 0;
    return std::clamp((value - r.min) / (r.max - r.min), 0.0, 1.0);
}

double remoteDragValue(const ParamRange &r, double start, double dyPixels, bool fine)
{
    double span = r.max - r.min;
    if (span <= 0)
        return r.min;
    double pixels = kDragPixels;
    if (r.stepped)
        pixels = std::max(pixels, std::round(span) * kStepPixels);
    if (fine)
        pixels *= kFineFactor;
    double v = std::clamp(start + dyPixels / pixels * span, r.min, r.max);
    if (r.stepped)
        v = std::clamp(std::round(v), std::ceil(r.min), std::floor(r.max));
    return v;
}

double remoteStepValue(const ParamRange &r, double value, double notches, bool fine)
{
    double span = r.max - r.min;
    if (span <= 0 || notches == 0)
        return std::clamp(value, r.min, r.max);
    if (r.stepped) {
        double steps =
            notches > 0 ? std::max(1.0, std::round(notches)) : std::min(-1.0, std::round(notches));
        return std::clamp(std::round(value) + steps, std::ceil(r.min), std::floor(r.max));
    }
    double step = span / kWheelSteps / (fine ? kFineFactor : 1);
    return std::clamp(value + notches * step, r.min, r.max);
}

RemoteControlsView::RemoteControlsView(Platform &platform, PluginInstance &instance,
                                       std::function<void()> onClosed)
    : CanvasView(platform, instance, std::move(onClosed), "Remote Controls")
{}

RemoteControlsView::~RemoteControlsView()
{
    close();
}

bool RemoteControlsView::open(std::string &err)
{
    if (window_)
        return true;
    if (!plugin()) {
        err = "no plugin";
        return false;
    }
    readParamInfo();
    readPages();
    if (!openWindow(remote_layout::kWidth, remote_layout::kHeight, err))
        return false;
    instance_.addObserver(this);
    observing_ = true;
    window_->show();
    window_->invalidate();
    return true;
}

void RemoteControlsView::close()
{
    endDrag();
    if (observing_) {
        instance_.removeObserver(this);
        observing_ = false;
    }
    closeWindow();
}

void RemoteControlsView::hide()
{
    endDrag();
    CanvasView::hide();
}

void RemoteControlsView::readParamInfo()
{
    info_.clear();
    auto *params = instance_.params();
    if (!params)
        return;
    uint32_t n = params->count(plugin());
    for (uint32_t i = 0; i < n; ++i) {
        clap_param_info_t info{};
        if (params->get_info(plugin(), i, &info))
            info_[info.id] = info;
    }
}

void RemoteControlsView::readPages()
{
    clap_id current = page_ < (int)pages_.size() ? pages_[(size_t)page_].id : CLAP_INVALID_ID;
    pages_.clear();
    fallback_ = false;
    if (auto *rc = instance_.remoteControls()) {
        uint32_t n = rc->count(plugin());
        for (uint32_t i = 0; i < n; ++i) {
            clap_remote_controls_page_t p{};
            if (!rc->get(plugin(), i, &p))
                continue;
            Page page;
            page.section = fixedString(p.section_name);
            page.name = fixedString(p.page_name);
            page.id = p.page_id;
            std::copy(std::begin(p.param_ids), std::end(p.param_ids), page.params.begin());
            pages_.push_back(page);
        }
    }
    if (pages_.empty() && instance_.params()) {
        // the first visible params, so a plugin without pages still has something to turn
        Page page;
        page.section = "Params";
        page.name = "First 8";
        page.params.fill(CLAP_INVALID_ID);
        auto *params = instance_.params();
        uint32_t n = params->count(plugin());
        size_t k = 0;
        for (uint32_t i = 0; i < n && k < page.params.size(); ++i) {
            clap_param_info_t info{};
            if (params->get_info(plugin(), i, &info) && !(info.flags & CLAP_PARAM_IS_HIDDEN))
                page.params[k++] = info.id;
        }
        if (k > 0) {
            pages_.push_back(page);
            fallback_ = true;
        }
    }
    page_ = 0;
    for (size_t i = 0; i < pages_.size(); ++i)
        if (pages_[i].id == current && current != CLAP_INVALID_ID)
            page_ = (int)i;
    loadSlots();
}

void RemoteControlsView::loadSlots()
{
    endDrag();
    for (auto &s : slots_)
        s = Slot{};
    if (page_ < (int)pages_.size()) {
        auto &p = pages_[(size_t)page_];
        for (size_t i = 0; i < slots_.size(); ++i) {
            auto &s = slots_[i];
            s.id = p.params[i];
            auto it = s.id == CLAP_INVALID_ID ? info_.end() : info_.find(s.id);
            if (it == info_.end())
                continue;
            s.present = true;
            s.info = it->second;
            s.value = s.info.default_value;
        }
    }
    readValues();
}

void RemoteControlsView::readValues()
{
    auto *params = instance_.params();
    for (auto &s : slots_) {
        double v = 0;
        if (s.present && params && params->get_value(plugin(), s.id, &v))
            s.value = v;
    }
    invalidateWindow();
}

ParamRange RemoteControlsView::range(const Slot &s) const
{
    return {s.info.min_value, s.info.max_value, (s.info.flags & CLAP_PARAM_IS_STEPPED) != 0};
}

RemoteViewModel RemoteControlsView::model() const
{
    RemoteViewModel m;
    m.pluginName = instance_.descriptor() ? instance_.descriptor()->name : "";
    m.pageCount = (int)pages_.size();
    m.page = page_;
    m.selected = selected_;
    m.active = dragSlot_;
    if (pages_.empty()) {
        m.hasSlots = false;
        m.pageName = "no pages";
        m.notice = "this plugin has no remote controls and no params";
        return m;
    }
    auto &p = pages_[(size_t)page_];
    m.section = p.section;
    m.pageName = p.name;
    if (fallback_)
        m.notice = "no remote control pages; showing the first params";
    if (pages_.size() > 1 && pages_.size() <= (size_t)remote_layout::kMaxTabs)
        for (auto &pg : pages_)
            m.pageTabs.push_back(pg.name);
    auto *params = instance_.params();
    for (size_t i = 0; i < slots_.size(); ++i) {
        auto &s = slots_[i];
        auto &ms = m.slots[i];
        if (!s.present)
            continue;
        ms.present = true;
        ms.readOnly = (s.info.flags & CLAP_PARAM_IS_READONLY) != 0;
        ms.name = fixedString(s.info.name);
        auto r = range(s);
        ms.kind = remoteKind(r);
        ms.detents = remoteDetents(r);
        ms.normalised = remoteNormalised(r, s.value);
        char text[128] = {};
        if (!params || !params->value_to_text(plugin(), s.id, s.value, text, sizeof(text)) ||
            !text[0])
            std::snprintf(text, sizeof(text), "%.3f", s.value);
        ms.value = fixedString(text);
    }
    return m;
}

void RemoteControlsView::paint(Canvas &canvas, double scale)
{
    auto m = model();
    bool whole = canvasChanged(canvas, scale);
    bool changedElsewhere = false;
    auto slots = remoteSlotsToPaint(painted_, m, changedElsewhere);
    if (whole || changedElsewhere) {
        renderRemoteControls(canvas, m, scale);
    } else {
        for (int i = 0; i < kRemoteSlots; ++i)
            if (slots[(size_t)i])
                renderRemoteSlot(canvas, m, i, scale);
    }
    painted_ = std::move(m);
}

int RemoteControlsView::slotAt(int x, int y) const
{
    for (int i = 0; i < kRemoteSlots; ++i)
        if (remote_layout::slot(i).inset(4).contains(x, y))
            return i;
    return -1;
}

bool RemoteControlsView::editable(int slot) const
{
    if (slot < 0 || slot >= kRemoteSlots)
        return false;
    auto &s = slots_[(size_t)slot];
    return s.present && !(s.info.flags & CLAP_PARAM_IS_READONLY);
}

void RemoteControlsView::setPage(int index)
{
    if (pages_.empty())
        return;
    index = std::clamp(index, 0, (int)pages_.size() - 1);
    if (index == page_)
        return;
    page_ = index;
    loadSlots();
}

void RemoteControlsView::movePage(int delta)
{
    int n = (int)pages_.size();
    if (n > 1)
        setPage(((page_ + delta) % n + n) % n);
}

void RemoteControlsView::editOnce(int slot, double value)
{
    auto &s = slots_[(size_t)slot];
    if (!editable(slot) || value == s.value)
        return;
    // a full queue drops the edit, so the slot keeps what the plugin has
    if (!instance_.setParamValue(s.id, value))
        return;
    s.value = value;
    invalidateWindow();
}

void RemoteControlsView::endDrag()
{
    if (dragSlot_ >= 0)
        invalidateWindow();
    dragSlot_ = -1;
}

void RemoteControlsView::onMouseDown(int x, int y, MouseButton button, uint32_t mods, int clicks)
{
    if (button != MouseButton::Left)
        return;
    using namespace remote_layout;
    if (prevButton().contains(x, y)) {
        movePage(-1);
        return;
    }
    if (nextButton().contains(x, y)) {
        movePage(1);
        return;
    }
    int count = (int)pages_.size();
    if (!fallback_)
        for (int i = 0; i < count; ++i)
            if (tab(i, count).contains(x, y)) {
                setPage(i);
                return;
            }
    int k = slotAt(x, y);
    if (k < 0 || !slots_[(size_t)k].present)
        return;
    endDrag();
    selected_ = k;
    invalidateWindow();
    if (!editable(k))
        return;
    auto &s = slots_[(size_t)k];
    auto r = range(s);
    if (remoteKind(r) == RemoteControlKind::Switch) {
        // every click flips, so a double click leaves it where it was
        editOnce(k, remoteNormalised(r, s.value) >= 0.5 ? r.min : r.max);
        return;
    }
    if (clicks >= 2) {
        editOnce(k, s.info.default_value);
        return;
    }
    dragSlot_ = k;
    dragStartY_ = y;
    dragStart_ = s.value;
    dragFine_ = (mods & kModShift) != 0;
}

void RemoteControlsView::onMouseMove(int x, int y, uint32_t mods)
{
    if (dragSlot_ < 0)
        return;
    auto &s = slots_[(size_t)dragSlot_];
    bool fine = (mods & kModShift) != 0;
    if (fine != dragFine_) {
        // re-anchor so switching precision does not jump
        dragFine_ = fine;
        dragStart_ = s.value;
        dragStartY_ = y;
    }
    editOnce(dragSlot_, remoteDragValue(range(s), dragStart_, dragStartY_ - y, fine));
}

void RemoteControlsView::onMouseUp(int x, int y, MouseButton button, uint32_t mods)
{
    if (button == MouseButton::Left)
        endDrag();
}

void RemoteControlsView::onWheel(int x, int y, double dy, uint32_t mods)
{
    int k = slotAt(x, y);
    if (k == dragSlot_ || !editable(k))
        return;
    auto &s = slots_[(size_t)k];
    auto r = range(s);
    if (r.stepped) {
        // trackpads send fractions; a stepped param moves once a whole notch builds up
        wheelCarry_ += dy;
        dy = std::trunc(wheelCarry_);
        wheelCarry_ -= dy;
        if (dy == 0)
            return;
    }
    editOnce(k, remoteStepValue(r, s.value, dy, (mods & kModShift) != 0));
}

void RemoteControlsView::onKey(KeyCode key, bool down, bool repeat, uint32_t mods)
{
    if (!down)
        return;
    bool shift = (mods & kModShift) != 0;
    if (int d = keyDigit(key); d >= 1 && d <= kRemoteSlots) {
        selected_ = d - 1;
        invalidateWindow();
        return;
    }
    switch (key) {
    case KeyCode::Left:
        movePage(-1);
        break;
    case KeyCode::Right:
        movePage(1);
        break;
    case KeyCode::Tab:
        movePage(shift ? -1 : 1);
        break;
    case KeyCode::Up:
    case KeyCode::Down: {
        if (dragSlot_ == selected_ || !editable(selected_))
            break;
        auto &s = slots_[(size_t)selected_];
        editOnce(selected_, remoteStepValue(range(s), s.value, key == KeyCode::Up ? 1 : -1, shift));
        break;
    }
    default:
        break;
    }
}

void RemoteControlsView::paramValueChanged(clap_id id, double value)
{
    for (size_t i = 0; i < slots_.size(); ++i) {
        auto &s = slots_[i];
        // while dragging the drag owns the value, so a late echo cannot pull it back
        if (!s.present || s.id != id || s.value == value || (int)i == dragSlot_)
            continue;
        s.value = value;
        invalidateWindow();
    }
}

void RemoteControlsView::paramsRescanned(clap_param_rescan_flags flags)
{
    if (flags & (CLAP_PARAM_RESCAN_ALL | CLAP_PARAM_RESCAN_INFO)) {
        readParamInfo();
        readPages();
        return;
    }
    if (flags & CLAP_PARAM_RESCAN_VALUES)
        readValues();
    else
        invalidateWindow();
}

void RemoteControlsView::remoteControlsChanged()
{
    readPages();
}

void RemoteControlsView::remoteControlsPageSuggested(clap_id pageId)
{
    for (size_t i = 0; i < pages_.size(); ++i)
        if (pages_[i].id == pageId && !fallback_)
            setPage((int)i);
}

} // namespace deh
